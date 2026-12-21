# aes40.spec - AES function table: opcode, name, and the number of
# int_in, int_out, addr_in and addr_out entries each function uses,
# as documented for Atari AES 4.0 (MultiTOS) and earlier.
#
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# Columns: opcode name nintin nintout naddrin naddrout since
#   since = first AES version with the call ("1.0", "1.4", "3.3", "4.0"),
#           or "pcgem" for PC-GEM calls that Atari's AES never had.
#           A trailing "?" marks counts that sources disagree on: a
#           mismatch is then reported as a warning, not a failure.
#
# SOURCES: every count has been checked against
#   - The Atari Compendium (Scott Sanders, SDS 1992), section 6, the
#     crys_if() control table and each function's BINDING entry; and
#   - Atari's "AES 4.0 For MultiTOS" programmer's documentation
#     (9/27/92 - 11/19/92) for appl_find, appl_init, appl_read,
#     appl_search, appl_getinfo, graf_mouse, menu_bar, menu_register,
#     menu_popup/attach/istart/settings, rsrc_rcfix, shel_get, shel_put
#     and shel_write.
# The Compendium's crys_if() table lists rsrc_rcfix as 0,0,0; its own
# rsrc_rcfix entry and the AES 4.0 document both give addr_in[0] in and
# int_out[0] out, which is what is used here.
# wind_new: no int_out (Compendium: "the return value is reserved").
#
10  appl_init       0  1 0 0  1.0
11  appl_read       2  1 1 0  1.0
12  appl_write      2  1 1 0  1.0
13  appl_find       0  1 1 0  1.0
14  appl_tplay      2  1 1 0  1.0
15  appl_trecord    1  1 1 0  1.0
16  appl_bvset      2  1 0 0  pcgem
17  appl_yield      0  1 0 0  pcgem
18  appl_search     1  3 1 0  4.0
19  appl_exit       0  1 0 0  1.0
20  evnt_keybd      0  1 0 0  1.0
21  evnt_button     3  5 0 0  1.0
22  evnt_mouse      5  5 0 0  1.0
23  evnt_mesag      0  1 1 0  1.0
24  evnt_timer      2  1 0 0  1.0
25  evnt_multi      16 7 1 0  1.0
26  evnt_dclick     2  1 0 0  1.0
30  menu_bar        1  1 1 0  1.0
31  menu_icheck     2  1 1 0  1.0
32  menu_ienable    2  1 1 0  1.0
33  menu_tnormal    2  1 1 0  1.0
34  menu_text       1  1 2 0  1.0
35  menu_register   1  1 1 0  1.0
36  menu_popup      2  1 2 0  3.3
37  menu_attach     2  1 2 0  3.3
38  menu_istart     3  1 1 0  3.3
39  menu_settings   1  1 1 0  3.3
40  objc_add        2  1 1 0  1.0
41  objc_delete     1  1 1 0  1.0
42  objc_draw       6  1 1 0  1.0
43  objc_find       4  1 1 0  1.0
44  objc_offset     1  3 1 0  1.0
45  objc_order      2  1 1 0  1.0
46  objc_edit       4  2 1 0  1.0
47  objc_change     8  1 1 0  1.0
48  objc_sysvar     4  3 0 0  3.4
50  form_do         1  1 1 0  1.0
51  form_dial       9  1 0 0  1.0
52  form_alert      1  1 1 0  1.0
53  form_error      1  1 0 0  1.0
54  form_center     0  5 1 0  1.0
55  form_keybd      3  3 1 0  1.0
56  form_button     2  2 1 0  1.0
70  graf_rubbox     4  3 0 0  1.0
71  graf_dragbox    8  3 0 0  1.0
72  graf_mbox       6  1 0 0  1.0
73  graf_growbox    8  1 0 0  1.0
74  graf_shrinkbox  8  1 0 0  1.0
75  graf_watchbox   4  1 1 0  1.0
76  graf_slidebox   3  1 1 0  1.0
77  graf_handle     0  5 0 0  1.0
78  graf_mouse      1  1 1 0  1.0
79  graf_mkstate    0  5 0 0  1.0
80  scrp_read       0  1 1 0  1.0
81  scrp_write      0  1 1 0  1.0
82  scrp_clear      0  1 0 0  pcgem
90  fsel_input      0  2 2 0  1.0
91  fsel_exinput    0  2 3 0  1.4
100 wind_create     5  1 0 0  1.0
101 wind_open       5  1 0 0  1.0
102 wind_close      1  1 0 0  1.0
103 wind_delete     1  1 0 0  1.0
104 wind_get        2  5 0 0  1.0
105 wind_set        6  1 0 0  1.0
106 wind_find       2  1 0 0  1.0
107 wind_update     1  1 0 0  1.0
108 wind_calc       6  5 0 0  1.0
109 wind_new        0  0 0 0  1.4
110 rsrc_load       0  1 1 0  1.0
111 rsrc_free       0  1 0 0  1.0
112 rsrc_gaddr      2  1 0 1  1.0
113 rsrc_saddr      2  1 1 0  1.0
114 rsrc_obfix      1  1 1 0  1.0
115 rsrc_rcfix      0  1 1 0  4.0
120 shel_read       0  1 2 0  1.0
121 shel_write      3  1 2 0  1.0
122 shel_get        1  1 1 0  1.0
123 shel_put        1  1 1 0  1.0
124 shel_find       0  1 1 0  1.0
125 shel_envrn      0  1 2 0  1.0
126 shel_rdef       0  1 2 0  pcgem
127 shel_wdef       0  1 2 0  pcgem
130 appl_getinfo    1  5 0 0  4.0
