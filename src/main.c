/*
 * main.c - LSDB Engine Interactive CLI
 *
 * Provides an interactive command-line interface for the LSDB Engine.
 * Supports loading topologies, viewing the LSDB and routing table,
 * triggering SPF, managing route policies, and simulating link events.
 *
 * Usage:
 *   lsdb-engine [topology-file]
 *   lsdb-engine --demo
 */

#include "engine.h"
#include "log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <ctype.h>

static engine_t *g_engine = NULL;
static volatile bool g_quit = false;

static void signal_handler(int sig)
{
    (void)sig;
    g_quit = true;
    printf("\nShutting down...\n");
}

/* ---- Built-in Demo Topology ---- */

/*
 * Creates a sample 5-router OSPF network:
 *
 *     10.0.12.0/24     10.0.23.0/24
 *  R1 ----------- R2 ----------- R3
 *  |               |               |
 *  | 10.0.14.0/24  | 10.0.25.0/24  | 10.0.35.0/24
 *  |               |               |
 *  R4 ----------- R5 ----------- R3
 *     10.0.45.0/24     (alternate)
 *
 *  R1: 1.1.1.1   R2: 2.2.2.2   R3: 3.3.3.3
 *  R4: 4.4.4.4   R5: 5.5.5.5
 *
 *  R4 is ABR (flags B)
 *  R5 is ASBR (flags E) redistributing 172.16.0.0/16
 */
static void load_demo_topology(engine_t *eng)
{
    uint32_t r1 = ip_to_u32("1.1.1.1");
    uint32_t r2 = ip_to_u32("2.2.2.2");
    uint32_t r3 = ip_to_u32("3.3.3.3");
    uint32_t r4 = ip_to_u32("4.4.4.4");
    uint32_t r5 = ip_to_u32("5.5.5.5");

    /* R1 Router LSA */
    lsa_t *lsa_r1 = lsa_create(LSA_TYPE_ROUTER, r1, r1);
    lsa_add_router_link(lsa_r1, r2, ip_to_u32("10.0.12.1"), LINK_TYPE_P2P, 10);
    lsa_add_router_link(lsa_r1, r4, ip_to_u32("10.0.14.1"), LINK_TYPE_P2P, 20);
    lsa_add_router_link(lsa_r1, ip_to_u32("10.0.12.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 10);
    lsa_add_router_link(lsa_r1, ip_to_u32("10.0.14.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 20);
    lsa_add_router_link(lsa_r1, ip_to_u32("10.0.1.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 1);
    lsa_r1->checksum = lsa_compute_checksum(lsa_r1);
    engine_submit_lsa(eng, lsa_r1);

    /* R2 Router LSA */
    lsa_t *lsa_r2 = lsa_create(LSA_TYPE_ROUTER, r2, r2);
    lsa_add_router_link(lsa_r2, r1, ip_to_u32("10.0.12.2"), LINK_TYPE_P2P, 10);
    lsa_add_router_link(lsa_r2, r3, ip_to_u32("10.0.23.2"), LINK_TYPE_P2P, 15);
    lsa_add_router_link(lsa_r2, r5, ip_to_u32("10.0.25.2"), LINK_TYPE_P2P, 10);
    lsa_add_router_link(lsa_r2, ip_to_u32("10.0.12.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 10);
    lsa_add_router_link(lsa_r2, ip_to_u32("10.0.23.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 15);
    lsa_add_router_link(lsa_r2, ip_to_u32("10.0.25.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 10);
    lsa_add_router_link(lsa_r2, ip_to_u32("10.0.2.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 1);
    lsa_r2->checksum = lsa_compute_checksum(lsa_r2);
    engine_submit_lsa(eng, lsa_r2);

    /* R3 Router LSA */
    lsa_t *lsa_r3 = lsa_create(LSA_TYPE_ROUTER, r3, r3);
    lsa_add_router_link(lsa_r3, r2, ip_to_u32("10.0.23.3"), LINK_TYPE_P2P, 15);
    lsa_add_router_link(lsa_r3, r5, ip_to_u32("10.0.35.3"), LINK_TYPE_P2P, 25);
    lsa_add_router_link(lsa_r3, ip_to_u32("10.0.23.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 15);
    lsa_add_router_link(lsa_r3, ip_to_u32("10.0.35.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 25);
    lsa_add_router_link(lsa_r3, ip_to_u32("10.0.3.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 1);
    lsa_r3->checksum = lsa_compute_checksum(lsa_r3);
    engine_submit_lsa(eng, lsa_r3);

    /* R4 Router LSA (ABR) */
    lsa_t *lsa_r4 = lsa_create(LSA_TYPE_ROUTER, r4, r4);
    lsa_r4->body.router.flags = ROUTER_FLAG_B;
    lsa_add_router_link(lsa_r4, r1, ip_to_u32("10.0.14.4"), LINK_TYPE_P2P, 20);
    lsa_add_router_link(lsa_r4, r5, ip_to_u32("10.0.45.4"), LINK_TYPE_P2P, 10);
    lsa_add_router_link(lsa_r4, ip_to_u32("10.0.14.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 20);
    lsa_add_router_link(lsa_r4, ip_to_u32("10.0.45.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 10);
    lsa_add_router_link(lsa_r4, ip_to_u32("10.0.4.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 1);
    lsa_add_router_link(lsa_r4, ip_to_u32("192.168.0.0"),
                        ip_to_u32("255.255.0.0"), LINK_TYPE_STUB, 5);
    lsa_r4->checksum = lsa_compute_checksum(lsa_r4);
    engine_submit_lsa(eng, lsa_r4);

    /* R5 Router LSA (ASBR) */
    lsa_t *lsa_r5 = lsa_create(LSA_TYPE_ROUTER, r5, r5);
    lsa_r5->body.router.flags = ROUTER_FLAG_E;
    lsa_add_router_link(lsa_r5, r2, ip_to_u32("10.0.25.5"), LINK_TYPE_P2P, 10);
    lsa_add_router_link(lsa_r5, r3, ip_to_u32("10.0.35.5"), LINK_TYPE_P2P, 25);
    lsa_add_router_link(lsa_r5, r4, ip_to_u32("10.0.45.5"), LINK_TYPE_P2P, 10);
    lsa_add_router_link(lsa_r5, ip_to_u32("10.0.25.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 10);
    lsa_add_router_link(lsa_r5, ip_to_u32("10.0.35.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 25);
    lsa_add_router_link(lsa_r5, ip_to_u32("10.0.45.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 10);
    lsa_add_router_link(lsa_r5, ip_to_u32("10.0.5.0"),
                        ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 1);
    lsa_r5->checksum = lsa_compute_checksum(lsa_r5);
    engine_submit_lsa(eng, lsa_r5);

    /* External LSA from R5: 172.16.0.0/16 */
    lsa_t *ext = lsa_create(LSA_TYPE_EXTERNAL, r5, ip_to_u32("172.16.0.0"));
    ext->body.external.network_mask = ip_to_u32("255.255.0.0");
    ext->body.external.metric = 100;
    ext->body.external.e_bit = true;  /* E2 */
    ext->body.external.forwarding_addr = 0;
    ext->checksum = lsa_compute_checksum(ext);
    engine_submit_lsa(eng, ext);

    printf("Demo topology loaded: 5 routers, 7 links, 1 external route\n");
}

/* ---- Demo Route Policy ---- */

static void setup_demo_policy(engine_t *eng)
{
    /* Create a prefix-list to filter private networks */
    prefix_list_t *pl = policy_create_prefix_list(eng->policy, "FILTER-RFC1918");
    policy_add_prefix_entry(pl, 10, PREFIX_ACTION_DENY,
                             ip_to_u32("10.0.0.0"), 8, 8, 32);
    policy_add_prefix_entry(pl, 20, PREFIX_ACTION_DENY,
                             ip_to_u32("172.16.0.0"), 12, 12, 32);
    policy_add_prefix_entry(pl, 30, PREFIX_ACTION_DENY,
                             ip_to_u32("192.168.0.0"), 16, 16, 32);
    policy_add_prefix_entry(pl, 100, PREFIX_ACTION_PERMIT,
                             0, 0, 0, 32);  /* Permit everything else */

    /* Create a prefix-list for default route */
    prefix_list_t *pl_default = policy_create_prefix_list(eng->policy, "DEFAULT-ONLY");
    policy_add_prefix_entry(pl_default, 10, PREFIX_ACTION_PERMIT, 0, 0, 0, 0);

    /* Create a route-map for redistribution */
    route_map_t *rm = policy_create_route_map(eng->policy, "REDIST-FILTER");

    route_map_match_t match1 = {
        .type = MATCH_TYPE_PREFIX_LIST,
    };
    strncpy(match1.value.prefix_list_name, "FILTER-RFC1918", MAX_POLICY_NAME_LEN - 1);
    route_map_set_t set1 = {
        .type = SET_ACTION_METRIC,
        .value = 500,
    };
    policy_add_route_map_entry(rm, 10, PREFIX_ACTION_PERMIT, &match1, &set1);

    printf("Demo route policies configured: prefix-list FILTER-RFC1918, "
           "DEFAULT-ONLY, route-map REDIST-FILTER\n");
}

/* ---- CLI Command Handlers ---- */

static void cmd_help(void)
{
    printf("\n");
    printf("=== LSDB Engine Commands ===\n");
    printf("\n");
    printf("  show lsdb              - Display the Link State Database\n");
    printf("  show routes            - Display the IP routing table\n");
    printf("  show spf               - Display SPF statistics\n");
    printf("  show stats             - Display engine statistics\n");
    printf("  show prefix-list NAME  - Display a prefix-list\n");
    printf("  show route-map NAME    - Display a route-map\n");
    printf("\n");
    printf("  spf run                - Trigger SPF computation\n");
    printf("  load FILE              - Load topology from file\n");
    printf("\n");
    printf("  sim link-down R1 R2    - Simulate link failure between R1 and R2\n");
    printf("  sim link-cost R1 R2 N  - Change link cost between R1 and R2 to N\n");
    printf("\n");
    printf("  lookup IP              - Lookup route for destination IP\n");
    printf("  filter PREFIX/LEN NAME - Test prefix against a prefix-list\n");
    printf("\n");
    printf("  log debug|info|warn|error - Set log level\n");
    printf("  help                   - Show this help\n");
    printf("  quit                   - Exit the engine\n");
    printf("\n");
}

static void cmd_show_lsdb(engine_t *eng)
{
    lsdb_dump(eng->lsdb, stdout);
}

static void cmd_show_routes(engine_t *eng)
{
    route_table_dump(eng->rtable, stdout);
}

static void cmd_show_spf(engine_t *eng)
{
    spf_dump_tree(eng->spf, stdout);
}

static void cmd_show_stats(engine_t *eng)
{
    engine_dump_stats(eng, stdout);
}

static void cmd_spf_run(engine_t *eng)
{
    printf("Triggering SPF computation...\n");
    engine_trigger_spf(eng);
    /* Give the SPF thread time to process */
    usleep(100000);
}

static void cmd_lookup(engine_t *eng, const char *ip_str)
{
    uint32_t dest = ip_to_u32(ip_str);
    if (dest == 0) {
        printf("Invalid IP address: %s\n", ip_str);
        return;
    }

    route_entry_t route;
    if (route_table_lookup(eng->rtable, dest, &route) == LSDB_OK) {
        char dest_str[IP_ADDR_STRLEN], nh_str[IP_ADDR_STRLEN], adv_str[IP_ADDR_STRLEN];
        u32_to_ip(route.dest_prefix, dest_str, sizeof(dest_str));
        u32_to_ip(route.next_hop, nh_str, sizeof(nh_str));
        u32_to_ip(route.adv_router, adv_str, sizeof(adv_str));
        printf("Match: %s %s/%u via %s, metric %u, adv %s\n",
               route_type_str(route.type),
               dest_str, route.prefix_len,
               nh_str, route.metric, adv_str);
    } else {
        printf("No route found for %s\n", ip_str);
    }
}

static void cmd_filter_test(engine_t *eng, const char *prefix_str,
                             const char *list_name)
{
    char net_str[IP_ADDR_STRLEN];
    unsigned int plen;
    if (sscanf(prefix_str, "%15[^/]/%u", net_str, &plen) != 2) {
        printf("Invalid prefix format. Use: filter IP/LEN NAME\n");
        return;
    }

    prefix_list_t *pl = policy_find_prefix_list(eng->policy, list_name);
    if (!pl) {
        printf("Prefix-list '%s' not found\n", list_name);
        return;
    }

    uint32_t net = ip_to_u32(net_str);
    prefix_action_t result = policy_evaluate_prefix(pl, net, (uint8_t)plen);
    printf("Prefix %s evaluated against '%s': %s\n",
           prefix_str, list_name,
           result == PREFIX_ACTION_PERMIT ? "PERMIT" : "DENY");
}

static void cmd_sim_link_down(engine_t *eng, const char *r1_str, const char *r2_str)
{
    uint32_t r1 = ip_to_u32(r1_str);
    uint32_t r2 = ip_to_u32(r2_str);

    if (r1 == 0 || r2 == 0) {
        printf("Invalid router IDs\n");
        return;
    }

    /* Look up R1's Router LSA and remove the link to R2 */
    lsa_key_t key = { .type = LSA_TYPE_ROUTER, .link_state_id = r1, .adv_router = r1 };
    lsa_t *lsa = lsdb_lookup(eng->lsdb, &key);
    if (!lsa) {
        printf("Router LSA for %s not found\n", r1_str);
        return;
    }

    /* Create updated LSA without the link to R2 */
    lsa_t *new_lsa = lsa_create(LSA_TYPE_ROUTER, r1, r1);
    new_lsa->seq_number = lsa->seq_number + 1;
    new_lsa->body.router.flags = lsa->body.router.flags;

    for (uint16_t i = 0; i < lsa->body.router.num_links; i++) {
        if (lsa->body.router.links[i].link_id != r2 ||
            lsa->body.router.links[i].type != LINK_TYPE_P2P) {
            lsa_add_router_link(new_lsa,
                                lsa->body.router.links[i].link_id,
                                lsa->body.router.links[i].link_data,
                                lsa->body.router.links[i].type,
                                lsa->body.router.links[i].metric);
        }
    }

    new_lsa->checksum = lsa_compute_checksum(new_lsa);
    engine_submit_lsa(eng, new_lsa);
    lsa_free(lsa);

    /* Also update R2's LSA to remove link to R1 */
    lsa_key_t key2 = { .type = LSA_TYPE_ROUTER, .link_state_id = r2, .adv_router = r2 };
    lsa_t *lsa2 = lsdb_lookup(eng->lsdb, &key2);
    if (lsa2) {
        lsa_t *new_lsa2 = lsa_create(LSA_TYPE_ROUTER, r2, r2);
        new_lsa2->seq_number = lsa2->seq_number + 1;
        new_lsa2->body.router.flags = lsa2->body.router.flags;

        for (uint16_t i = 0; i < lsa2->body.router.num_links; i++) {
            if (lsa2->body.router.links[i].link_id != r1 ||
                lsa2->body.router.links[i].type != LINK_TYPE_P2P) {
                lsa_add_router_link(new_lsa2,
                                    lsa2->body.router.links[i].link_id,
                                    lsa2->body.router.links[i].link_data,
                                    lsa2->body.router.links[i].type,
                                    lsa2->body.router.links[i].metric);
            }
        }

        new_lsa2->checksum = lsa_compute_checksum(new_lsa2);
        engine_submit_lsa(eng, new_lsa2);
        lsa_free(lsa2);
    }

    printf("Simulated link-down between %s and %s\n", r1_str, r2_str);
    printf("SPF will recompute automatically.\n");
}

static void cmd_sim_link_cost(engine_t *eng, const char *r1_str,
                               const char *r2_str, uint32_t new_cost)
{
    uint32_t r1 = ip_to_u32(r1_str);
    uint32_t r2 = ip_to_u32(r2_str);

    if (r1 == 0 || r2 == 0) {
        printf("Invalid router IDs\n");
        return;
    }

    lsa_key_t key = { .type = LSA_TYPE_ROUTER, .link_state_id = r1, .adv_router = r1 };
    lsa_t *lsa = lsdb_lookup(eng->lsdb, &key);
    if (!lsa) {
        printf("Router LSA for %s not found\n", r1_str);
        return;
    }

    /* Create updated LSA with new cost */
    lsa_t *new_lsa = lsa_clone(lsa);
    new_lsa->seq_number = lsa->seq_number + 1;
    new_lsa->install_time = time(NULL);
    new_lsa->age = 0;

    for (uint16_t i = 0; i < new_lsa->body.router.num_links; i++) {
        if (new_lsa->body.router.links[i].link_id == r2 &&
            new_lsa->body.router.links[i].type == LINK_TYPE_P2P) {
            new_lsa->body.router.links[i].metric = new_cost;
        }
    }

    new_lsa->checksum = lsa_compute_checksum(new_lsa);
    engine_submit_lsa(eng, new_lsa);
    lsa_free(lsa);

    printf("Changed link cost %s -> %s to %u\n", r1_str, r2_str, new_cost);
}

static void cmd_show_prefix_list(engine_t *eng, const char *name)
{
    prefix_list_t *pl = policy_find_prefix_list(eng->policy, name);
    if (!pl) {
        printf("Prefix-list '%s' not found\n", name);
        return;
    }
    policy_dump_prefix_list(pl, stdout);
}

static void cmd_show_route_map(engine_t *eng, const char *name)
{
    route_map_t *rm = policy_find_route_map(eng->policy, name);
    if (!rm) {
        printf("Route-map '%s' not found\n", name);
        return;
    }
    policy_dump_route_map(rm, stdout);
}

/* ---- CLI Main Loop ---- */

static void run_cli(engine_t *eng)
{
    char line[256];

    printf("\nLSDB Engine v1.0 - High Performance Link-State Database\n");
    printf("Type 'help' for available commands.\n\n");

    while (!g_quit) {
        printf("lsdb-engine> ");
        fflush(stdout);

        if (!fgets(line, sizeof(line), stdin))
            break;

        /* Strip trailing whitespace */
        size_t len = strlen(line);
        while (len > 0 && isspace((unsigned char)line[len-1]))
            line[--len] = '\0';

        if (len == 0)
            continue;

        /* Parse command */
        char cmd1[64] = "", cmd2[64] = "", arg1[64] = "", arg2[64] = "";
        unsigned int num_arg = 0;
        int n = sscanf(line, "%63s %63s %63s %63s %u",
                        cmd1, cmd2, arg1, arg2, &num_arg);

        if (strcmp(cmd1, "help") == 0 || strcmp(cmd1, "?") == 0) {
            cmd_help();
        } else if (strcmp(cmd1, "quit") == 0 || strcmp(cmd1, "exit") == 0) {
            break;
        } else if (strcmp(cmd1, "show") == 0) {
            if (strcmp(cmd2, "lsdb") == 0)
                cmd_show_lsdb(eng);
            else if (strcmp(cmd2, "routes") == 0 || strcmp(cmd2, "route") == 0)
                cmd_show_routes(eng);
            else if (strcmp(cmd2, "spf") == 0)
                cmd_show_spf(eng);
            else if (strcmp(cmd2, "stats") == 0)
                cmd_show_stats(eng);
            else if (strcmp(cmd2, "prefix-list") == 0 && n >= 3)
                cmd_show_prefix_list(eng, arg1);
            else if (strcmp(cmd2, "route-map") == 0 && n >= 3)
                cmd_show_route_map(eng, arg1);
            else
                printf("Unknown show command. Try: show lsdb|routes|spf|stats|prefix-list|route-map\n");
        } else if (strcmp(cmd1, "spf") == 0 && strcmp(cmd2, "run") == 0) {
            cmd_spf_run(eng);
        } else if (strcmp(cmd1, "load") == 0 && n >= 2) {
            engine_load_topology(eng, cmd2);
            /* Wait for processing then trigger SPF via the engine thread */
            usleep(200000);
            engine_trigger_spf(eng);
            usleep(300000);
        } else if (strcmp(cmd1, "lookup") == 0 && n >= 2) {
            cmd_lookup(eng, cmd2);
        } else if (strcmp(cmd1, "filter") == 0 && n >= 3) {
            cmd_filter_test(eng, cmd2, arg1);
        } else if (strcmp(cmd1, "sim") == 0) {
            if (strcmp(cmd2, "link-down") == 0 && n >= 4) {
                cmd_sim_link_down(eng, arg1, arg2);
                usleep(200000);
            } else if (strcmp(cmd2, "link-cost") == 0 && n >= 5) {
                cmd_sim_link_cost(eng, arg1, arg2, num_arg);
                usleep(200000);
            } else {
                printf("Usage: sim link-down R1 R2  or  sim link-cost R1 R2 COST\n");
            }
        } else if (strcmp(cmd1, "log") == 0 && n >= 2) {
            if (strcmp(cmd2, "debug") == 0) log_set_level(LOG_LEVEL_DEBUG);
            else if (strcmp(cmd2, "info") == 0) log_set_level(LOG_LEVEL_INFO);
            else if (strcmp(cmd2, "warn") == 0) log_set_level(LOG_LEVEL_WARN);
            else if (strcmp(cmd2, "error") == 0) log_set_level(LOG_LEVEL_ERROR);
            else printf("Unknown log level. Use: debug|info|warn|error\n");
        } else {
            printf("Unknown command: '%s'. Type 'help' for usage.\n", cmd1);
        }
    }
}

/* ---- Main ---- */

static void print_usage(const char *prog)
{
    printf("Usage: %s [OPTIONS]\n\n", prog);
    printf("Options:\n");
    printf("  --demo           Load built-in demo topology\n");
    printf("  --file FILE      Load topology from configuration file\n");
    printf("  --router-id ID   Set local router ID (default: 1.1.1.1)\n");
    printf("  --log-level LVL  Set log level: debug|info|warn|error (default: info)\n");
    printf("  --help           Show this help message\n");
    printf("\nExamples:\n");
    printf("  %s --demo\n", prog);
    printf("  %s --file topology.conf --router-id 1.1.1.1\n", prog);
}

int main(int argc, char *argv[])
{
    bool demo_mode = false;
    const char *topo_file = NULL;
    const char *router_id_str = "1.1.1.1";
    log_level_t log_level = LOG_LEVEL_INFO;

    /* Parse arguments */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--demo") == 0) {
            demo_mode = true;
        } else if (strcmp(argv[i], "--file") == 0 && i + 1 < argc) {
            topo_file = argv[++i];
        } else if (strcmp(argv[i], "--router-id") == 0 && i + 1 < argc) {
            router_id_str = argv[++i];
        } else if (strcmp(argv[i], "--log-level") == 0 && i + 1 < argc) {
            i++;
            if (strcmp(argv[i], "debug") == 0) log_level = LOG_LEVEL_DEBUG;
            else if (strcmp(argv[i], "info") == 0) log_level = LOG_LEVEL_INFO;
            else if (strcmp(argv[i], "warn") == 0) log_level = LOG_LEVEL_WARN;
            else if (strcmp(argv[i], "error") == 0) log_level = LOG_LEVEL_ERROR;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown argument: %s\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        }
    }

    /* Initialize logging */
    log_init(log_level, stderr);

    /* Set up signal handler */
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    /* Create engine */
    engine_config_t config = {
        .local_router_id = ip_to_u32(router_id_str),
        .spf_delay_ms    = 200,    /* 200ms hold-down */
        .aging_interval_s = 60,    /* Age-out scan every 60s */
        .log_level       = log_level,
    };

    g_engine = engine_create(&config);
    if (!g_engine) {
        fprintf(stderr, "Failed to create engine\n");
        return 1;
    }

    /* Start engine threads */
    if (engine_start(g_engine) != LSDB_OK) {
        fprintf(stderr, "Failed to start engine\n");
        engine_destroy(g_engine);
        return 1;
    }

    /* Load topology */
    if (demo_mode) {
        load_demo_topology(g_engine);
        setup_demo_policy(g_engine);
        /* Wait for LSAs to be processed, then trigger SPF via the engine thread */
        usleep(500000);
        engine_trigger_spf(g_engine);
        usleep(300000);  /* Give SPF thread time to complete */
    } else if (topo_file) {
        engine_load_topology(g_engine, topo_file);
        usleep(500000);
        engine_trigger_spf(g_engine);
        usleep(300000);
    }

    /* Run interactive CLI */
    run_cli(g_engine);

    /* Cleanup */
    engine_stop(g_engine);
    engine_destroy(g_engine);

    printf("Goodbye.\n");
    return 0;
}
