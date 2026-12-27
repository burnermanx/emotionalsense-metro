/* Link Charts: gives the Clazziquai Edition the NM/HD/MX charts of the Black Square's Link Disc, read at run time from the
 * player's own Black Square disc (<data>/editions/bs_kr/disc/PSP_GAME/USRDIR/linkdata). Nothing is stored; see docs/link-charts.md. */
#pragma once

/* After the module is loaded and psp_io_set_root done. `data` = the CE data folder. Off (no virtual files registered) when
 * EMOTIONALSENSE_METRO_LINK_CHARTS=0, the Black Square is not prepared, or anything does not check out (one log line says why). */
void metro_link_charts_init(const char *data);

/* NET_RULE_* (net_link.h): the Link Charts are in use, the Memory Stick data.tpa is there (CE: Season 2; BS: Install Data). Both sides of a Network match must agree. */
unsigned metro_link_charts_rules(void);

/* Library mode: free the virtual data.tpa/common_script buffers and files before the module is unloaded. Safe repeatedly. */
void metro_link_charts_shutdown(void);
