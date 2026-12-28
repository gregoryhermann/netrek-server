/* Check at compile time that structures sent to clients, or saved in
   files, have the same layout with every compiler and host.  The sizes
   and offsets are those of the server as built by GCC for 64-bit Linux.
   A failure means that clients or saved player databases would break. */

#include "config.h"
#include <stddef.h>
#include <stdio.h>
#include "defs.h"
#include "struct.h"
#include "packets.h"

#define SIZE(s, n) _Static_assert(sizeof(struct s) == (n), "size of struct " #s)
#define AT(s, f, n) \
  _Static_assert(offsetof(struct s, f) == (n), "offset of " #s "." #f)

/* packets */
SIZE(mesg_spacket, 84);
SIZE(plyr_info_spacket, 4);
SIZE(kills_spacket, 8);
SIZE(player_spacket, 12);
SIZE(torp_info_spacket, 8);
SIZE(torp_spacket, 12);
SIZE(phaser_spacket, 16);
SIZE(plasma_info_spacket, 8);
SIZE(plasma_spacket, 12);
SIZE(warning_spacket, 84);
SIZE(motd_spacket, 84);
SIZE(you_spacket, 32);
SIZE(queue_spacket, 4);
SIZE(status_spacket, 28);
SIZE(planet_spacket, 12);
SIZE(ping_cpacket, 12);
SIZE(ping_spacket, 8);
SIZE(pickok_spacket, 4);
SIZE(login_spacket, 104);
SIZE(flags_spacket, 8);
SIZE(mask_spacket, 4);
SIZE(pstatus_spacket, 4);
SIZE(badversion_spacket, 4);
SIZE(hostile_spacket, 4);
SIZE(stats_spacket, 56);
SIZE(plyr_login_spacket, 52);
SIZE(reserved_spacket, 20);
SIZE(planet_loc_spacket, 28);
SIZE(scan_spacket, 28);
SIZE(udp_reply_spacket, 8);
SIZE(sequence_spacket, 4);
SIZE(sc_sequence_spacket, 4);
SIZE(mesg_cpacket, 84);
SIZE(speed_cpacket, 4);
SIZE(dir_cpacket, 4);
SIZE(phaser_cpacket, 4);
SIZE(plasma_cpacket, 4);
SIZE(torp_cpacket, 4);
SIZE(quit_cpacket, 4);
SIZE(login_cpacket, 52);
SIZE(outfit_cpacket, 4);
SIZE(war_cpacket, 4);
SIZE(practr_cpacket, 4);
SIZE(shield_cpacket, 4);
SIZE(repair_cpacket, 4);
SIZE(orbit_cpacket, 4);
SIZE(planlock_cpacket, 4);
SIZE(playlock_cpacket, 4);
SIZE(bomb_cpacket, 4);
SIZE(beam_cpacket, 4);
SIZE(cloak_cpacket, 4);
SIZE(det_torps_cpacket, 4);
SIZE(det_mytorp_cpacket, 4);
SIZE(copilot_cpacket, 4);
SIZE(refit_cpacket, 4);
SIZE(tractor_cpacket, 4);
SIZE(repress_cpacket, 4);
SIZE(coup_cpacket, 4);
SIZE(socket_cpacket, 8);
SIZE(options_cpacket, 104);
SIZE(bye_cpacket, 4);
SIZE(dockperm_cpacket, 4);
SIZE(updates_cpacket, 8);
SIZE(resetstats_cpacket, 4);
SIZE(reserved_cpacket, 36);
SIZE(scan_cpacket, 4);
SIZE(udp_req_cpacket, 8);
SIZE(sequence_cpacket, 4);
SIZE(planet_cpacket, 12);
SIZE(shortreq_cpacket, 4);
SIZE(threshold_cpacket, 4);
SIZE(shortreply_spacket, 8);
SIZE(you_short_spacket, 12);
SIZE(youss_spacket, 12);
SIZE(planet_s_spacket, 6);
SIZE(warning_s_spacket, 4);
SIZE(player_s_spacket, 12);
SIZE(player_s2_spacket, 12);
SIZE(torp_s_spacket, 24);
SIZE(mesg_s_spacket, 85);
SIZE(mesg_s_cpacket, 84);
SIZE(kills_s_spacket, 68);
SIZE(phaser_s_spacket, 12);
SIZE(stats_s_spacket, 36);
SIZE(oggv_cpacket, 3);
SIZE(ship_cap_spacket, 60);
SIZE(generic_32_spacket, 32);
SIZE(flags_all_spacket, 8);
SIZE(feature_spacket, 88);
SIZE(feature_cpacket, 88);
SIZE(rank_spacket, 40);
SIZE(ltd_spacket, 324);

#ifdef STATS_PACKED
/* saved in the global file and the player database */
SIZE(status, 40);
SIZE(ltd_stats, 324);
SIZE(stats, 2700);
SIZE(statentry, 2732);
AT(status, armsbomb, 8);
AT(status, timeprod, 28);
AT(status, gameup, 36);
AT(ltd_stats, kills.max, 4);
#endif

int main(void)
{
  puts("layout: ok");
  return 0;
}
