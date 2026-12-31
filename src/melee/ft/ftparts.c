#include "ftparts.h"
#include "ft/ft_0877.h"

#include "fighter.h"
#include "ftdata.h"
#include "ftmaterial.h"

#include "ftparts.static.h"

#include "inlines.h"
#include "placeholder.h"
#include "types.h"

#include "ft/forward.h"

#include <dolphin/mtx.h>
#include <dolphin/os/OSError.h>
#include <sysdolphin/baselib/aobj.h>
#include <sysdolphin/baselib/class.h>
#include <sysdolphin/baselib/debug.h>
#include <sysdolphin/baselib/displayfunc.h>
#include <sysdolphin/baselib/gobj.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/memory.h>
#include <sysdolphin/baselib/mtx.h>
#include <sysdolphin/baselib/perf.h>
#include <sysdolphin/baselib/pobj.h>
#include <sysdolphin/baselib/util.h>
#include <melee/lb/lbrefract.h>
#define MAX_FT_PARTS 140

#ifdef MSL_CORE_NATIVE
#include "platform/memory.h"
#include "runtime/fighter_pose.h"
#include "runtime/context.h"
#include "runtime/source_state.h"
// GALE01 part admission for the supported headless domain. The table closes
// source-owned hit/hurt/contact descriptors, ECB/IK and dynamics chains,
// capture/throw and article attachments, wind emitters, character-special
// anchors, and every skeleton ancestor. Source owners: ft/{ftaction.c,ftcoll.c,ftdynamics.c,
// ft_0899.c,ft_0CDD.c}, ft/chara/ftCommon/ftCo_Attack100.c, and the supported
// character/item callsites that address fp->parts directly.
// Rows for new characters are derived from PlCo.dat/Pl<Xx>.dat by
// tools/build/derive_gameplay_parts_mask.py (anchored to the audited Luigi
// row, which it reproduces bit-exactly).
static const u8 gameplay_part_masks[FTKIND_MAX][MAX_FT_PARTS] = {
    // mewtwo: 46 live / 22 cold of 68 parts
    [FTKIND_MEWTWO] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [7] = 1, [8] = 1, [9] = 1, [10] = 1, [11] = 1, [12] = 1,
        [13] = 1, [14] = 1, [15] = 1, [16] = 1, [17] = 1, [18] = 1,
        [19] = 1, [20] = 1, [21] = 1, [22] = 1, [23] = 1, [24] = 1,
        [25] = 1, [26] = 1, [27] = 1, [28] = 1, [29] = 1, [30] = 1,
        [31] = 1, [32] = 1, [35] = 1, [36] = 1, [37] = 1, [38] = 1,
        [42] = 1, [43] = 1, [44] = 1, [52] = 1, [53] = 1, [54] = 1,
        [55] = 1, [58] = 1, [65] = 1, [66] = 1,
    },
    // gamewatch: 37 live / 16 cold of 53 parts
    [FTKIND_GAMEWATCH] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [9] = 1, [10] = 1, [11] = 1, [12] = 1, [14] = 1,
        [15] = 1, [17] = 1, [19] = 1, [20] = 1, [21] = 1, [24] = 1,
        [25] = 1, [26] = 1, [27] = 1, [29] = 1, [32] = 1, [34] = 1,
        [35] = 1, [36] = 1, [37] = 1, [38] = 1, [39] = 1, [40] = 1,
        [43] = 1, [44] = 1, [45] = 1, [46] = 1, [47] = 1, [48] = 1,
        [51] = 1,
    },
    [FTKIND_KOOPA] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [10] = 1, [14] = 1,
        [15] = 1, [16] = 1, [17] = 1, [18] = 1, [19] = 1, [29] = 1,
        [30] = 1, [31] = 1, [32] = 1, [33] = 1, [34] = 1, [35] = 1,
        [36] = 1, [37] = 1, [38] = 1, [46] = 1, [47] = 1, [48] = 1,
        [49] = 1, [50] = 1, [51] = 1, [55] = 1, [58] = 1, [59] = 1,
        [60] = 1, [61] = 1, [62] = 1, [65] = 1, [69] = 1, [70] = 1,
        [71] = 1, [74] = 1,
    },

    [FTKIND_FOX] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [11] = 1, [12] = 1,
        [13] = 1, [14] = 1, [15] = 1, [17] = 1, [18] = 1, [19] = 1,
        [21] = 1, [22] = 1, [23] = 1, [24] = 1, [25] = 1,
        [26] = 1, [27] = 1, [28] = 1, [29] = 1, [30] = 1, [40] = 1,
        [41] = 1, [53] = 1, [54] = 1, [55] = 1, [56] = 1, [57] = 1,
        [67] = 1, [68] = 1, [69] = 1, [71] = 1,
    },
    [FTKIND_CAPTAIN] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [6] = 1,
        [7] = 1, [8] = 1, [9] = 1, [10] = 1, [12] = 1, [13] = 1,
        [14] = 1, [15] = 1, [16] = 1, [18] = 1, [19] = 1, [21] = 1,
        [22] = 1, [23] = 1, [24] = 1, [25] = 1, [26] = 1, [27] = 1,
        [28] = 1, [38] = 1, [39] = 1, [42] = 1, [44] = 1, [45] = 1,
        [46] = 1, [47] = 1, [57] = 1, [58] = 1, [59] = 1, [61] = 1,
    },
    [FTKIND_SEAK] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [11] = 1, [12] = 1,
        [13] = 1, [14] = 1, [15] = 1, [17] = 1, [18] = 1, [19] = 1,
        [20] = 1, [21] = 1, [22] = 1, [23] = 1, [24] = 1, [25] = 1,
        [26] = 1, [35] = 1, [36] = 1, [39] = 1, [40] = 1, [41] = 1,
        [42] = 1, [43] = 1, [52] = 1, [53] = 1, [54] = 1, [56] = 1,
    },
    [FTKIND_PEACH] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [10] = 1, [11] = 1,
        [12] = 1, [13] = 1, [14] = 1, [15] = 1, [16] = 1, [17] = 1,
        [18] = 1, [19] = 1, [20] = 1, [21] = 1, [22] = 1, [23] = 1,
        [24] = 1, [25] = 1, [26] = 1, [27] = 1, [28] = 1, [29] = 1,
        [30] = 1, [31] = 1, [32] = 1, [33] = 1, [34] = 1, [35] = 1,
        [36] = 1, [37] = 1, [38] = 1, [39] = 1, [40] = 1, [41] = 1,
        [42] = 1, [43] = 1, [44] = 1, [45] = 1, [46] = 1, [47] = 1,
        [48] = 1, [49] = 1, [50] = 1, [51] = 1, [52] = 1, [53] = 1,
        [54] = 1, [55] = 1, [56] = 1, [57] = 1, [58] = 1, [59] = 1,
        [60] = 1, [61] = 1, [62] = 1, [63] = 1, [64] = 1, [65] = 1,
        [66] = 1, [67] = 1, [69] = 1, [70] = 1, [71] = 1, [72] = 1,
        [74] = 1, [75] = 1, [76] = 1, [77] = 1, [86] = 1, [87] = 1,
        [88] = 1, [89] = 1, [90] = 1, [91] = 1, [92] = 1, [95] = 1,
        [96] = 1, [97] = 1, [98] = 1, [100] = 1, [109] = 1, [110] = 1,
        [111] = 1, [112] = 1,
    },
    [FTKIND_PURIN] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [11] = 1, [12] = 1,
        [26] = 1, [27] = 1, [28] = 1, [29] = 1, [30] = 1, [31] = 1,
        [32] = 1, [33] = 1, [34] = 1, [35] = 1, [36] = 1, [37] = 1,
        [38] = 1, [39] = 1, [40] = 1, [41] = 1, [42] = 1, [43] = 1,
        [44] = 1, [45] = 1, [46] = 1, [47] = 1, [48] = 1,
    },
    [FTKIND_LUIGI] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [10] = 1, [11] = 1,
        [12] = 1, [13] = 1, [22] = 1, [23] = 1, [24] = 1, [29] = 1,
        [30] = 1, [31] = 1, [32] = 1, [33] = 1, [42] = 1, [43] = 1,
        [44] = 1, [47] = 1, [48] = 1, [49] = 1, [50] = 1, [51] = 1,
        [53] = 1, [54] = 1, [55] = 1, [56] = 1, [57] = 1, [59] = 1,
    },
    [FTKIND_MARIO] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [10] = 1, [11] = 1,
        [12] = 1, [13] = 1, [22] = 1, [23] = 1, [24] = 1, [29] = 1,
        [30] = 1, [31] = 1, [32] = 1, [33] = 1, [42] = 1, [43] = 1,
        [44] = 1, [47] = 1, [48] = 1, [49] = 1, [50] = 1, [51] = 1,
        [53] = 1, [54] = 1, [55] = 1, [56] = 1, [57] = 1, [59] = 1,
    },
    [FTKIND_DRMARIO] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [10] = 1, [11] = 1,
        [12] = 1, [13] = 1, [22] = 1, [23] = 1, [24] = 1, [29] = 1,
        [30] = 1, [31] = 1, [32] = 1, [33] = 1, [42] = 1, [43] = 1,
        [44] = 1, [52] = 1, [53] = 1, [54] = 1, [55] = 1, [56] = 1,
        [58] = 1, [59] = 1, [60] = 1, [61] = 1, [62] = 1, [63] = 1,
        [64] = 1, [65] = 1, [66] = 1, [67] = 1, [68] = 1, [69] = 1,
        [70] = 1, [71] = 1, [72] = 1, [74] = 1, [75] = 1, [76] = 1,
        [77] = 1, [78] = 1, [79] = 1, [80] = 1, [81] = 1, [82] = 1,
        [83] = 1, [84] = 1,
    },
    // popo: 36 live / 13 cold of 49 parts
    [FTKIND_POPO] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [7] = 1, [8] = 1, [9] = 1, [10] = 1, [11] = 1, [14] = 1,
        [15] = 1, [18] = 1, [19] = 1, [22] = 1, [23] = 1, [24] = 1,
        [25] = 1, [26] = 1, [29] = 1, [30] = 1, [31] = 1, [35] = 1,
        [36] = 1, [37] = 1, [38] = 1, [39] = 1, [40] = 1, [41] = 1,
        [42] = 1, [43] = 1, [44] = 1, [45] = 1, [46] = 1, [47] = 1,
    },
    // nana: 36 live / 13 cold of 49 parts
    [FTKIND_NANA] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [7] = 1, [8] = 1, [9] = 1, [10] = 1, [11] = 1, [14] = 1,
        [15] = 1, [18] = 1, [19] = 1, [22] = 1, [23] = 1, [24] = 1,
        [25] = 1, [26] = 1, [29] = 1, [30] = 1, [31] = 1, [35] = 1,
        [36] = 1, [37] = 1, [38] = 1, [39] = 1, [40] = 1, [41] = 1,
        [42] = 1, [43] = 1, [44] = 1, [45] = 1, [46] = 1, [47] = 1,
    },
    // donkey: 42 live / 33 cold of 75 parts
    [FTKIND_DONKEY] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [15] = 1, [16] = 1,
        [17] = 1, [18] = 1, [19] = 1, [25] = 1, [26] = 1, [27] = 1,
        [28] = 1, [29] = 1, [30] = 1, [31] = 1, [32] = 1, [33] = 1,
        [34] = 1, [43] = 1, [44] = 1, [49] = 1, [50] = 1, [51] = 1,
        [52] = 1, [53] = 1, [62] = 1, [63] = 1, [64] = 1, [66] = 1,
        [67] = 1, [68] = 1, [69] = 1, [70] = 1, [71] = 1, [73] = 1,
    },
    // yoshi: 43 live / 27 cold of 70 parts
    [FTKIND_YOSHI] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [10] = 1, [12] = 1,
        [13] = 1, [14] = 1, [15] = 1, [16] = 1, [17] = 1, [19] = 1,
        [20] = 1, [21] = 1, [22] = 1, [23] = 1, [24] = 1, [25] = 1,
        [26] = 1, [27] = 1, [28] = 1, [29] = 1, [30] = 1, [31] = 1,
        [37] = 1, [38] = 1, [42] = 1, [43] = 1, [54] = 1, [55] = 1,
        [56] = 1, [57] = 1, [58] = 1, [65] = 1, [66] = 1, [67] = 1,
        [68] = 1,
    },
    // ganon: 55 live / 29 cold of 84 parts
    [FTKIND_GANON] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [10] = 1, [11] = 1,
        [12] = 1, [13] = 1, [14] = 1, [15] = 1, [17] = 1, [18] = 1,
        [20] = 1, [21] = 1, [22] = 1, [23] = 1, [24] = 1, [25] = 1,
        [26] = 1, [27] = 1, [28] = 1, [37] = 1, [38] = 1, [39] = 1,
        [40] = 1, [41] = 1, [42] = 1, [43] = 1, [44] = 1, [45] = 1,
        [46] = 1, [47] = 1, [48] = 1, [49] = 1, [50] = 1, [51] = 1,
        [52] = 1, [53] = 1, [54] = 1, [64] = 1, [65] = 1, [66] = 1,
        [67] = 1, [68] = 1, [69] = 1, [78] = 1, [79] = 1, [80] = 1,
        [82] = 1,
    },
    // pikachu: 35 live / 18 cold of 53 parts
    [FTKIND_PIKACHU] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [10] = 1, [14] = 1,
        [15] = 1, [16] = 1, [19] = 1, [22] = 1, [23] = 1, [24] = 1,
        [25] = 1, [26] = 1, [31] = 1, [32] = 1, [33] = 1, [34] = 1,
        [35] = 1, [39] = 1, [40] = 1, [41] = 1, [42] = 1, [43] = 1,
        [47] = 1, [48] = 1, [49] = 1, [50] = 1, [51] = 1,
    },
    // pichu: 38 live / 8 cold of 46 parts
    [FTKIND_PICHU] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [7] = 1, [8] = 1, [9] = 1, [10] = 1, [11] = 1, [15] = 1,
        [16] = 1, [17] = 1, [18] = 1, [19] = 1, [20] = 1, [21] = 1,
        [22] = 1, [23] = 1, [24] = 1, [25] = 1, [26] = 1, [27] = 1,
        [31] = 1, [32] = 1, [33] = 1, [34] = 1, [35] = 1, [36] = 1,
        [37] = 1, [38] = 1, [39] = 1, [40] = 1, [41] = 1, [42] = 1,
        [43] = 1, [44] = 1,
    },
    // samus: 39 live / 21 cold of 60 parts
    [FTKIND_SAMUS] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [12] = 1, [13] = 1,
        [14] = 1, [15] = 1, [16] = 1, [18] = 1, [19] = 1, [20] = 1,
        [21] = 1, [22] = 1, [25] = 1, [26] = 1, [27] = 1, [28] = 1,
        [29] = 1, [30] = 1, [31] = 1, [37] = 1, [41] = 1, [42] = 1,
        [43] = 1, [44] = 1, [47] = 1, [48] = 1, [49] = 1, [50] = 1,
        [51] = 1, [56] = 1, [58] = 1,
    },
    // kirby: 32 live / 27 cold of 59 parts
    [FTKIND_KIRBY] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [11] = 1, [12] = 1, [35] = 1, [36] = 1, [37] = 1,
        [38] = 1, [39] = 1, [40] = 1, [41] = 1, [42] = 1, [43] = 1,
        [44] = 1, [45] = 1, [46] = 1, [47] = 1, [48] = 1, [49] = 1,
        [50] = 1, [51] = 1, [52] = 1, [53] = 1, [54] = 1, [55] = 1,
        [56] = 1, [57] = 1,
    },
    // ness: 36 live / 27 cold of 63 parts
    [FTKIND_NESS] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [7] = 1, [8] = 1, [9] = 1, [10] = 1, [11] = 1, [12] = 1,
        [13] = 1, [14] = 1, [23] = 1, [24] = 1, [25] = 1, [29] = 1,
        [30] = 1, [31] = 1, [32] = 1, [33] = 1, [42] = 1, [43] = 1,
        [44] = 1, [47] = 1, [48] = 1, [49] = 1, [50] = 1, [51] = 1,
        [54] = 1, [55] = 1, [56] = 1, [57] = 1, [58] = 1, [61] = 1,
    },
    // link: 46 live / 30 cold of 76 parts
    [FTKIND_LINK] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [11] = 1, [12] = 1,
        [13] = 1, [14] = 1, [15] = 1, [17] = 1, [18] = 1, [19] = 1,
        [20] = 1, [21] = 1, [22] = 1, [23] = 1, [24] = 1, [25] = 1,
        [26] = 1, [27] = 1, [28] = 1, [29] = 1, [35] = 1, [39] = 1,
        [40] = 1, [41] = 1, [42] = 1, [43] = 1, [44] = 1, [51] = 1,
        [52] = 1, [53] = 1, [54] = 1, [55] = 1, [64] = 1, [65] = 1,
        [66] = 1, [67] = 1, [68] = 1, [74] = 1,
    },
    // clink: 46 live / 34 cold of 80 parts
    [FTKIND_CLINK] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [11] = 1, [12] = 1,
        [13] = 1, [14] = 1, [15] = 1, [17] = 1, [18] = 1, [19] = 1,
        [20] = 1, [21] = 1, [22] = 1, [25] = 1, [26] = 1, [27] = 1,
        [28] = 1, [29] = 1, [30] = 1, [31] = 1, [37] = 1, [41] = 1,
        [42] = 1, [43] = 1, [44] = 1, [45] = 1, [46] = 1, [53] = 1,
        [54] = 1, [55] = 1, [56] = 1, [59] = 1, [68] = 1, [69] = 1,
        [70] = 1, [71] = 1, [72] = 1, [78] = 1,
    },
    [FTKIND_MARS] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [12] = 1, [13] = 1,
        [14] = 1, [15] = 1, [16] = 1, [21] = 1, [22] = 1, [25] = 1,
        [27] = 1, [28] = 1, [29] = 1, [31] = 1, [32] = 1, [33] = 1,
        [34] = 1, [40] = 1, [44] = 1, [45] = 1, [46] = 1, [47] = 1,
        [48] = 1, [49] = 1, [50] = 1, [51] = 1, [52] = 1, [53] = 1,
        [54] = 1, [55] = 1, [56] = 1, [57] = 1, [58] = 1, [59] = 1,
        [60] = 1, [67] = 1, [69] = 1, [70] = 1, [71] = 1, [73] = 1,
        [74] = 1, [75] = 1, [76] = 1, [85] = 1, [86] = 1, [88] = 1,
    },
    // emblem: 54 live / 38 cold of 92 parts
    [FTKIND_EMBLEM] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [13] = 1, [14] = 1,
        [15] = 1, [16] = 1, [17] = 1, [23] = 1, [24] = 1, [27] = 1,
        [29] = 1, [30] = 1, [31] = 1, [33] = 1, [34] = 1, [35] = 1,
        [36] = 1, [42] = 1, [46] = 1, [47] = 1, [48] = 1, [49] = 1,
        [50] = 1, [51] = 1, [52] = 1, [53] = 1, [54] = 1, [55] = 1,
        [56] = 1, [57] = 1, [58] = 1, [59] = 1, [60] = 1, [61] = 1,
        [62] = 1, [69] = 1, [71] = 1, [72] = 1, [73] = 1, [75] = 1,
        [76] = 1, [77] = 1, [78] = 1, [87] = 1, [88] = 1, [90] = 1,
    },
    [FTKIND_ZELDA] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [10] = 1, [11] = 1,
        [12] = 1, [13] = 1, [14] = 1, [15] = 1, [16] = 1, [17] = 1,
        [18] = 1, [19] = 1, [20] = 1, [21] = 1, [22] = 1, [23] = 1,
        [24] = 1, [25] = 1, [26] = 1, [27] = 1, [28] = 1, [29] = 1,
        [30] = 1, [31] = 1, [32] = 1, [33] = 1, [34] = 1, [35] = 1,
        [36] = 1, [37] = 1, [38] = 1, [39] = 1, [40] = 1, [41] = 1,
        [42] = 1, [43] = 1, [44] = 1, [45] = 1, [46] = 1, [47] = 1,
        [48] = 1, [49] = 1, [50] = 1, [51] = 1, [52] = 1, [53] = 1,
        [54] = 1, [55] = 1, [56] = 1, [57] = 1, [58] = 1, [59] = 1,
        [60] = 1, [61] = 1, [62] = 1, [63] = 1, [64] = 1, [65] = 1,
        [66] = 1, [67] = 1, [68] = 1, [71] = 1, [72] = 1, [73] = 1,
        [76] = 1, [77] = 1, [78] = 1, [79] = 1, [88] = 1, [89] = 1,
        [90] = 1, [91] = 1, [92] = 1, [93] = 1, [96] = 1, [99] = 1,
        [100] = 1, [101] = 1, [104] = 1, [113] = 1, [114] = 1, [115] = 1,
        [116] = 1,
    },
    [FTKIND_FALCO] = {
        [0] = 1, [1] = 1, [2] = 1, [3] = 1, [4] = 1, [5] = 1,
        [6] = 1, [7] = 1, [8] = 1, [9] = 1, [11] = 1, [12] = 1,
        [13] = 1, [14] = 1, [15] = 1, [17] = 1, [18] = 1, [19] = 1,
        [21] = 1, [22] = 1, [23] = 1, [24] = 1, [26] = 1, [27] = 1,
        [28] = 1, [29] = 1, [38] = 1, [39] = 1, [46] = 1, [47] = 1,
        [48] = 1, [49] = 1, [50] = 1, [52] = 1, [61] = 1, [62] = 1,
        [63] = 1, [65] = 1,
    },
};

const u8* ftParts_HeadlessGameplayMask(FighterKind kind)
{
    HSD_ASSERT(27, (unsigned) kind < FTKIND_MAX &&
                       gameplay_part_masks[kind][0] != 0);
    return gameplay_part_masks[kind];
}
#endif

HSD_JObjInfo ftJObj = { ftParts_JObjInfoInit };
HSD_JObjInfo ftIntpJObj = { ftParts_IntpJObjInfoInit };
HSD_PObjInfo ftPObj = { ftParts_PObjInfoInit };

void ftParts_JObjMakePositionMtx(HSD_JObj* jobj, Mtx mtx, Mtx rmtx)
{
    Fighter* fighter = (Fighter*) HSD_GObj_804D7814->user_data;

    hsdJObj.make_pmtx(jobj, mtx, rmtx);

    if (fighter->x34_scale.z != 1.0F) {
        Mtx temp_mtx;
        float scale_z = HSD_JObjGetScaleZ(jobj);
        float scale_y = HSD_JObjGetScaleY(jobj);
        float scale_x = HSD_JObjGetScaleX(jobj);
        MTXScale(temp_mtx, 1.0F / scale_x, 1.0F / scale_y, 1.0F / scale_z);
        MTXConcat(rmtx, temp_mtx, ft_jobj_scale.mtx);
        HSD_MtxInverse(rmtx, temp_mtx);
        MTXConcat(ft_jobj_scale.mtx, temp_mtx, ft_jobj_scale.mtx);
        ft_jobj_scale.has_z_scale = true;
    } else {
        ft_jobj_scale.has_z_scale = false;
    }
}

void ftParts_JObjInfoInit(void)
{
    hsdInitClassInfo(HSD_CLASS_INFO(&ftJObj), HSD_CLASS_INFO(&hsdJObj),
                     "fighter_class_library", "ft_jobj", sizeof(HSD_JObjInfo),
                     sizeof(HSD_JObj));
    HSD_JOBJ_INFO(&ftJObj)->make_pmtx = ftParts_JObjMakePositionMtx;
}

void ftParts_80073758(HSD_JObj* jobj)
{
    hsdChangeClass(jobj, &ftJObj);
}

s32 ftParts_IntpJObjLoad(HSD_JObj* jobj, HSD_Joint* joint, HSD_JObj* parent)
{
    HSD_DObjDesc* dobjdesc = joint->u.dobjdesc;
    s32 ret;
#ifdef MSL_CORE_HOSTED
    ret = msl_core_JObjLoadWithoutDObj(jobj, joint, parent);
#else
    joint->u.dobjdesc = NULL;
    ret = hsdJObj.load(jobj, joint, parent);
    joint->u.dobjdesc = dobjdesc;
#endif
    (void) dobjdesc;
    return ret;
}

void ftParts_IntpJObjInfoInit(void)
{
    hsdInitClassInfo(HSD_CLASS_INFO(&ftIntpJObj), HSD_CLASS_INFO(&hsdJObj),
                     "fighter_class_library", "ft_intp_jobj",
                     sizeof(HSD_JObjInfo), sizeof(HSD_JObj));
    HSD_JOBJ_INFO(&ftIntpJObj)->load = ftParts_IntpJObjLoad;
}

static inline PObjSetupFlag ftPartsGetSetupFlags(HSD_JObj* jobj,
                                                 u32 rendermode)
{
    PObjSetupFlag flags = SETUP_NONE;
    if (!(rendermode & RENDER_SHADOW)) {
        if (jobj->flags & JOBJ_LIGHTING) {
            flags |= SETUP_NORMAL;
        }
        if (_HSD_TObjGetCurrentByType(NULL, TEX_COORD_REFLECTION) != NULL) {
            flags |= SETUP_NORMAL | SETUP_REFLECTION;
        }
        if (_HSD_TObjGetCurrentByType(NULL, TEX_COORD_HILIGHT) != NULL) {
            flags |= SETUP_NORMAL | SETUP_HIGHLIGHT;
        }
    }
    return flags;
}

static inline void ftPartsSetupZScaleMtx(Mtx src, Mtx dst)
{
    Mtx scale_mtx;
    if (ft_jobj_scale.has_z_scale) {
        PSMTXConcat(ft_jobj_scale.mtx, src, scale_mtx);
        HSD_MtxInverseTranspose(scale_mtx, dst);
    } else {
        HSD_MtxInverseTranspose(src, dst);
    }
}

static inline void ftPartsSetupNrmMtx(HSD_JObj* jobj, Mtx mtx, GXPosNrmMtx id)
{
    if (jobj->flags & JOBJ_LIGHTING) {
        GXLoadNrmMtxImm(mtx, id);
        HSD_PerfCountMtxLoad();
    }
}

static inline void ftPartsSetupTexMtx(Mtx mtx, GXTexMtx id)
{
    GXLoadTexMtxImm(mtx, id, GX_MTX3x4);
    HSD_PerfCountMtxLoad();
}

void ftPartsSetupRigidMtx(HSD_PObj* pobj, Mtx vmtx, Mtx pmtx, u32 rendermode)
{
    HSD_JObj* jobj;
    MtxPtr tmp;          // r29
    PObjSetupFlag flags; // r28

    Mtx mtx;             // sp54
    HSD_JObj* mark_jobj; // sp50
    u32 mark;            // sp4C

    tmp = pmtx;
    jobj = HSD_JObjGetCurrent();
    HSD_PObjGetMtxMark(0, (void**) &mark_jobj, &mark);
    if (mark_jobj != jobj || mark != HSD_MTX_RIGID) {
        HSD_PObjSetMtxMark(0, jobj, HSD_MTX_RIGID);
        GXSetCurrentMtx(GX_PNMTX0);

        GXLoadPosMtxImm(tmp, GX_PNMTX0);
        HSD_PerfCountMtxLoad();
        flags = ftPartsGetSetupFlags(jobj, rendermode);
        if (flags & SETUP_NORMAL) {
            ftPartsSetupZScaleMtx(tmp, mtx);
            ftPartsSetupNrmMtx(jobj, mtx, GX_PNMTX0);

            if (flags & SETUP_NORMAL_PROJECTION) {
                ftPartsSetupTexMtx(mtx, GX_TEXMTX0);
            }
        }
    }
}

void ftPartsSetupSharedVtxMtx(HSD_PObj* pobj, MtxPtr vmtx, MtxPtr pmtx,
                              u32 rendermode)
{
    HSD_JObj* jobj;
    PObjSetupFlag flags = SETUP_NONE; // r28

    Mtx mtx0;            // spE4
    Mtx mtx1;            // spB4
    Mtx tmp;             // sp84
    HSD_JObj* mark_jobj; // sp80
    u32 mark;            // sp7C

    jobj = HSD_JObjGetCurrent();

    HSD_PObjGetMtxMark(0, (void**) &mark_jobj, &mark);
    if (mark_jobj != jobj && mark != HSD_MTX_RIGID) {
        flags |= SETUP_JOINT0;
    }
    HSD_PObjSetMtxMark(0, jobj, HSD_MTX_RIGID);

    HSD_PObjGetMtxMark(1, (void**) &mark_jobj, &mark);
    if (mark_jobj != pobj->u.jobj && mark != HSD_MTX_RIGID) {
        flags |= SETUP_JOINT1;
    }
    HSD_PObjSetMtxMark(1, pobj->u.jobj, HSD_MTX_RIGID);

    if (flags == SETUP_NONE) {
        return;
    }

    flags |= ftPartsGetSetupFlags(jobj, rendermode);

    if (flags | SETUP_NORMAL) {
        GXSetCurrentMtx(GX_PNMTX0);

        GXLoadPosMtxImm(pmtx, GX_PNMTX0);
        HSD_PerfCountMtxLoad();
        if (flags & SETUP_NORMAL) {
            ftPartsSetupZScaleMtx(pmtx, mtx0);
            ftPartsSetupNrmMtx(jobj, mtx0, GX_PNMTX0);

            if (flags & SETUP_NORMAL_PROJECTION) {
                ftPartsSetupTexMtx(mtx0, GX_TEXMTX0);
            }
        }
    }

    if (flags | SETUP_REFLECTION) {
        HSD_JObjSetupMatrix(pobj->u.jobj);
        PSMTXConcat(vmtx, pobj->u.jobj->mtx, tmp);

        GXLoadPosMtxImm(tmp, GX_PNMTX1);
        HSD_PerfCountMtxLoad();
        if (flags & SETUP_NORMAL) {
            ftPartsSetupZScaleMtx(tmp, mtx1);
            ftPartsSetupNrmMtx(jobj, mtx1, GX_PNMTX1);

            if (flags & SETUP_NORMAL_PROJECTION) {
                ftPartsSetupTexMtx(mtx1, GX_TEXMTX1);
            }
        }
    }
}

void ftPartsSetupEnvelopeMtx(HSD_PObj* pobj, MtxPtr vmtx, MtxPtr pmtx,
                             u32 rendermode)
{
    HSD_JObj* jobj;           // r23
    HSD_SList* envelope_list; // r22
    int i;                    // r21
    MtxPtr node_mtxp;         // r20
    Mtx spAC;                 // spAC
    MtxPtr mtxp;              // r19
    PObjSetupFlag flags;      // r17

    jobj = HSD_JObjGetCurrent();
    HSD_PObjClearMtxMark(NULL, HSD_MTX_ENVELOPE);
    flags = ftPartsGetSetupFlags(jobj, rendermode);
    node_mtxp = _HSD_mkEnvelopeModelNodeMtx(jobj, spAC);
    envelope_list = pobj->u.envelope_list;
    for (i = 0; i < 10 && envelope_list != NULL; i++) {
        Mtx mtx;                // sp7C
        Mtx tmp;                // sp4C
        HSD_Envelope* envelope; // r19
        u32 mtx_id;             // r18
        int envelope_count;     // r17

        envelope = envelope_list->data;
        mtx_id = HSD_Index2PosNrmMtx(i);
        envelope_count = 0;
        HSD_ASSERT(328, envelope);
        if (envelope->weight >= 1.0F) {
            HSD_JObjSetupMatrix(envelope->jobj);
            if (node_mtxp != NULL) {
                PSMTXConcat(envelope->jobj->mtx, envelope->jobj->envelopemtx,
                            mtx);
                mtxp = mtx;
            } else {
                mtxp = envelope->jobj->mtx;
            }
        } else {
            mtx[0][0] = mtx[0][1] = mtx[0][2] = mtx[0][3] = mtx[1][0] =
                mtx[1][1] = mtx[1][2] = mtx[1][3] = mtx[2][0] = mtx[2][1] =
                    mtx[2][2] = mtx[2][3] = 0.0F;
            while (envelope != NULL) {
                HSD_JObj* jp;
                HSD_ASSERT(348, envelope->jobj);
                jp = envelope->jobj;
                HSD_JObjSetupMatrix(jp);
                HSD_ASSERT(351, jp->mtx);
                HSD_ASSERT(352, jp->envelopemtx);
                PSMTXConcat(jp->mtx, jp->envelopemtx, tmp);
                HSD_MtxScaledAdd(tmp, mtx, mtx, envelope->weight);
                envelope = envelope->next;
                envelope_count++;
            }
            mtxp = mtx;
        }
        HSD_PerfCountEnvelopeBlending(envelope_count);
        if (node_mtxp != NULL) {
            PSMTXConcat(mtxp, node_mtxp, mtx);
        }
        PSMTXConcat(vmtx, mtxp, tmp);

        GXLoadPosMtxImm(tmp, mtx_id);
        HSD_PerfCountMtxLoad();
        if (flags & SETUP_NORMAL) {
            ftPartsSetupZScaleMtx(tmp, mtx);
            ftPartsSetupNrmMtx(jobj, mtx, mtx_id);

            if (flags & SETUP_NORMAL_PROJECTION) {
                ftPartsSetupTexMtx(mtx, HSD_Index2TexMtx(i));
            }
        }

        envelope_list = envelope_list->next;
    }
}

void ftParts_PObjSetupMtx(HSD_PObj* pobj, Mtx vmtx, Mtx pmtx, u32 rendermode)
{
    if (!ft_jobj_scale.has_z_scale) {
        hsdPObj.setup_mtx(pobj, vmtx, pmtx, rendermode);
        return;
    }
    switch (pobj_type(pobj)) {
    case POBJ_SKIN:
        if (pobj->u.jobj == NULL) {
            ftPartsSetupRigidMtx(pobj, vmtx, pmtx, rendermode);
        } else {
            ftPartsSetupSharedVtxMtx(pobj, vmtx, pmtx, rendermode);
        }
        break;
    case POBJ_SHAPEANIM:
        ftPartsSetupRigidMtx(pobj, vmtx, pmtx, rendermode);
        break;
    case POBJ_ENVELOPE:
        ftPartsSetupEnvelopeMtx(pobj, vmtx, pmtx, rendermode);
        break;
    }
}

void ftParts_PObjInfoInit(void)
{
    hsdInitClassInfo(HSD_CLASS_INFO(&ftPObj), HSD_CLASS_INFO(&hsdPObj),
                     "fighter_class_library", "ft_pobj", sizeof(HSD_PObjInfo),
                     sizeof(HSD_PObj));
    HSD_POBJ_INFO(&ftPObj)->load = lbRefract_PObjLoad;
    HSD_POBJ_INFO(&ftPObj)->setup_mtx = ftParts_PObjSetupMtx;
}

void ftPartsPObjSetDefaultClass(void)
{
    HSD_PObjSetDefaultClass(&ftPObj);
}

void ftPartsPObjClearDefaultClass(void)
{
    HSD_PObjSetDefaultClass(NULL);
}

void ftParts_80074194(Fighter* fighter, FighterBone* bone, HSD_JObj* jobj,
                      int* dobj_index, u32 tree_depth)
{
    HSD_DObj* dobj = HSD_JObjGetDObj(jobj);
    u32 jobj_flags = HSD_JObjGetFlags(jobj);
    int dobj_count = 0;
    HSD_MObj* mobj;

    PAD_STACK(8);

    bone->joint = jobj;

    bone->flags_b1 = true;
    bone->flags_b7 = jobj_flags & JOBJ_LIGHTING ? true : false;
    bone->flags2_b0 = jobj_flags & JOBJ_TEXGEN ? true : false;
    bone->flags2_b1 = jobj_flags & JOBJ_SPECULAR ? true : false;
    bone->flags2_b2 = jobj_flags & JOBJ_UNK_B18 ? true : false;
    bone->flags2_b3 = jobj_flags & JOBJ_UNK_B20 ? true : false;
    bone->flags2_b4 = jobj_flags & JOBJ_UNK_B19 ? true : false;
    bone->xC = tree_depth;

    while (true) {
        if (dobj == NULL) {
            break;
        }
        if (*dobj_index >= 124) {
            HSD_ASSERTREPORT(466, 0,
                             "fighter parts model dobj num over! player %d\n",
                             fighter->player_id);
        }
        fighter->dobj_list.data[*dobj_index] = dobj;
        mobj = dobj != NULL ? dobj->mobj : NULL;
        if (mobj != NULL) {
            hsdChangeClass(mobj, &ftMObj);
        }
        dobj = dobj != NULL ? dobj->next : NULL;
        dobj_count++;
        (*dobj_index)++;
    }
    if (dobj_count >= 128) {
        HSD_ASSERTREPORT(480, 0, "fighter dobj num over! player %d\n",
                         fighter->player_id);
    }
    if (*dobj_index != 0) {
        bone->xD = *dobj_index - 1;
    } else {
        bone->xD = 0;
    }
    bone->flags2_b6 = dobj_count != 0 ? true : false;
}

#ifdef MSL_CORE_NATIVE
#ifdef MSL_NATIVE_POSE
// ftData.x44 names the six collision samples by part. Their ancestors
// form the prefix used by the pose program. Keep the source loader and
// its preorder intact by supplying the allocation order up front.
static bool msl_rig_needs(HSD_Joint* joint, const u8* parts, u8* active,
                          unsigned* next, unsigned count, const ftData_x44_t* data)
{
    bool required = false;
    for (; joint; joint = joint->next) {
        HSD_ASSERT(501, *next < count);
        unsigned i = (*next)++;
        unsigned p = parts[i];
        bool hot = p == data->unk0 || p == data->unk2 || p == data->unk4 ||
                   p == data->unk6 || p == data->unk8 || p == data->unkA;
        if (!(joint->flags & JOBJ_INSTANCE))
            hot |= msl_rig_needs(joint->child, parts, active, next, count, data);
        active[i] = hot;
        required |= hot;
    }
    return required;
}

unsigned msl_rig_map(FighterKind kind, HSD_Joint* joint, u8* channel)
{
    u8 active[MAX_FT_PARTS] = {0}, part[MAX_FT_PARTS];
    unsigned count = 0, next = 0, hot = 0, cold = 0;
    const u8* keep = gameplay_part_masks[kind];
    if (!keep[0] || !ftPartsTable[kind] ||
        ftPartsTable[kind]->parts_num > MAX_FT_PARTS)
        return 0;
    for (int i = 0; i < ftPartsTable[kind]->parts_num; i++) {
        if (!ftParts_8007506C(kind, i))
            part[count++] = i;
    }
    msl_rig_needs(joint, part, active, &next, count, gFtDataList[kind]->x44);
    if (next != count)
        return 0;
    for (unsigned i = 0; i < count; i++)
        cold += active[i] && keep[part[i]];
    for (unsigned i = 0; i < count; i++)
        if (keep[part[i]])
            channel[active[i] ? hot++ : cold++] = i;
    return cold;
}

static void msl_rig_place(Fighter* fp, HSD_Joint* joint, const u8* parts,
                          const u8* keep, unsigned count)
{
    if (msl_core_memory_context()->sealed)
        return;
    u8 active[MAX_FT_PARTS] = { 0 };
    u8 rank[MAX_FT_PARTS];
    if (fp->ft_data->x44) {
        unsigned next = 0;
        msl_rig_needs(joint, parts, active, &next, count, fp->ft_data->x44);
        HSD_ASSERT(502, next == count);
    }
    unsigned cold = 0, hot = 0, placed = 0;
    for (unsigned i = 0; i < count; i++)
        cold += keep[i] && active[i];
    for (unsigned i = 0; i < count; i++) {
        if (keep[i])
            rank[placed++] = active[i] ? hot++ : cold++;
    }
    msl_class_place(sizeof(HSD_JObj), placed, rank);
}
#endif

static HSD_JObj* ftParts_HeadlessLoadCompact(Fighter* fp, HSD_Joint* joint,
                                             bool interpolation)
{
    const u8* live_parts = ftParts_HeadlessGameplayMask(fp->kind);
    u8 keep_by_node[MAX_FT_PARTS];
    u8 part_by_node[MAX_FT_PARTS];
    u8 depth_by_node[MAX_FT_PARTS];
    HSD_JObj* jobj_by_node[MAX_FT_PARTS];
    HSD_JObj* cold_jobj = NULL;
    HSD_JObj* root;
    bool has_cold_node = false;
    int part_count = ftPartsTable[fp->kind]->parts_num;
    int node_count = 0;
    int part;
    int node;

    HSD_ASSERT(498, part_count <= MAX_FT_PARTS);
    for (part = 0; part < part_count; ++part) {
        if (interpolation) {
            fp->parts[part].x4_jobj2 = NULL;
        } else {
            fp->parts[part].joint = NULL;
        }
        if (ftParts_8007506C(fp->kind, part) != 0) {
            continue;
        }
        HSD_ASSERT(499, node_count < MAX_FT_PARTS);
        part_by_node[node_count] = part;
        keep_by_node[node_count] = live_parts[part] != 0;
        has_cold_node |= !keep_by_node[node_count];
        if (!interpolation) {
            // Source FigaTree streams enumerate every costume-skeleton node.
            // Preserve that part-table membership for their source-index scan.
            // Attachment receives the cold sentinel for omitted presentation
            // nodes and lbAnim consumes those tracks without source work.
            // refs/melee/src/melee/ft/ftanim.c::{ftAnim_8006FCE4,
            //   ftAnim_8006FA58}
            fp->parts[part].flags_b1 = true;
        }
        node_count += 1;
    }
    HSD_ASSERT(500, node_count > 0 && keep_by_node[0]);
    HSD_ASSERT(500, has_cold_node);
#ifdef MSL_NATIVE_POSE
    msl_rig_place(fp, joint, part_by_node, keep_by_node, node_count);
#endif
    root = msl_core_HSD_JObjLoadJointFiltered(
        joint, keep_by_node, node_count, jobj_by_node, depth_by_node);
    for (node = 0; node < node_count; ++node) {
        HSD_JObj* jobj = jobj_by_node[node];
        part = part_by_node[node];
        if (jobj != NULL && jobj->aobj != NULL) {
            HSD_AObjRemove(jobj->aobj);
            jobj->aobj = NULL;
        }
        if (jobj == NULL) {
            if (cold_jobj == NULL) {
                // One detached source-class JObj stands in for every omitted
                // presentation part. Existing JObj/lbAnim cold guards suppress
                // animation ownership, while direct source SRT helpers remain
                // safe during blend and validation-reseed paths.
                // refs/melee/src/melee/ft/ftanim.c
                // refs/melee/src/sysdolphin/baselib/jobj.c
                cold_jobj = HSD_JObjAlloc();
                cold_jobj->flags |= JOBJ_MSL_GAMEPLAY_COLD;
                PSMTXIdentity(cold_jobj->mtx);
            }
            fp->parts[part].xC = depth_by_node[node];
            if (interpolation) {
                fp->parts[part].x4_jobj2 = cold_jobj;
            } else {
                fp->parts[part].joint = cold_jobj;
            }
            continue;
        }
        if (interpolation) {
            fp->parts[part].x4_jobj2 = jobj;
        } else {
            int dobj_count = 0;
            ftParts_80074194(fp, &fp->parts[part], jobj, &dobj_count,
                            depth_by_node[node]);
        }
    }
#ifdef MSL_NATIVE_POSE
    // Prove that the physical order used by the compiled motion matches
    // this allocation. Pools can be fragmented when actors are replaced.
    unsigned maximum = 0, placed = 0;
    for (node = 0; node < node_count; ++node)
        if (keep_by_node[node]) {
            HSD_JObj* j = jobj_by_node[node];
            size_t offset = (uintptr_t)j - (uintptr_t)root;
            if (offset >= MAX_FT_PARTS * sizeof(*j) || offset % sizeof(*j)) {
                placed = 0;
                break;
            }
            if (offset / sizeof(*j) > maximum)
                maximum = offset / sizeof(*j);
            j->msl_part = part_by_node[node];
            j->msl_rank = node;
            j->msl_count = 0;
            j->msl_width = 0;
            placed++;
        }
    root->msl_count = placed == maximum + 1 ? placed : 0;
#endif
    return root;
}

HSD_JObj* ftParts_HeadlessLoadMain(Fighter* fp, HSD_Joint* joint)
{
    HSD_JObj* root = ftParts_HeadlessLoadCompact(fp, joint, false);
#ifdef MSL_CORE_WASM
    int part_count = ftPartsTable[fp->kind]->parts_num;
    int part;
#endif
    msl_fighter_pose_register_tree(root);
#ifdef MSL_CORE_WASM
    for (part = 0; part < part_count; ++part) {
        HSD_JObj* jobj = fp->parts[part].joint;
        if (fp->parts[part].flags_b1 &&
            !(jobj->flags & JOBJ_MSL_GAMEPLAY_COLD))
        {
            msl_fighter_pose_bind_part(jobj, (uint8_t) part);
        }
    }
#endif
    // Init-only marker consumed by ftParts_SetupParts below. DObj state is
    // renderer-owned and the compact tree deliberately has no DObj list.
    fp->dobj_list.count = UINT32_MAX;
    return root;
}

HSD_JObj* ftParts_HeadlessLoadInterp(Fighter* fp, HSD_Joint* joint)
{
    HSD_JObj* root;
    HSD_JObjSetDefaultClass(HSD_CLASS_INFO(&ftIntpJObj));
    root = ftParts_HeadlessLoadCompact(fp, joint, true);
    HSD_JObjSetDefaultClass(NULL);
    msl_fighter_pose_register_tree(root);
    return root;
}
#endif

void ftParts_SetupParts(Fighter_GObj* fighter_obj)
{
    HSD_JObj* jobj = GET_JOBJ(fighter_obj);
    Fighter* fp = GET_FIGHTER(fighter_obj);
    u32 part = 0;
    u32 tree_depth = 0;
    int dobj_count = 0;

#ifdef MSL_CORE_NATIVE
    if (fp->dobj_list.count == UINT32_MAX) {
        fp->dobj_list.count = 0;
        return;
    }
#endif

    if (ftPartsTable[fp->kind]->parts_num > MAX_FT_PARTS) {
        HSD_ASSERTREPORT(503, 0, "fighter parts num over! player %d\n",
                         fp->player_id);
    }

    while (jobj != NULL) {
        if (ftParts_8007506C(fp->kind, part) != 0) {
            fp->parts[part].joint = NULL;
            part++;
            continue;
        }

        ftParts_80074194(fp, &fp->parts[part], jobj, &dobj_count, tree_depth);
        part++;

        if (!(HSD_JObjGetFlags(jobj) & JOBJ_INSTANCE) &&
            HSD_JObjGetChild(jobj) != NULL)
        {
            // Descend the left side of the tree
            jobj = HSD_JObjGetChild(jobj);
            tree_depth++;
            continue;
        }

        if (HSD_JObjGetNext(jobj) != NULL) {
            // Visit bottom nodes from left to right
            jobj = HSD_JObjGetNext(jobj);
            continue;
        }

        while (true) {
            if (HSD_JObjGetParent(jobj) == NULL) {
                // Finished
                jobj = NULL;
                break;
            }

            // Go back up the tree until we can continue to the right
            if (HSD_JObjGetNext(HSD_JObjGetParent(jobj)) != NULL) {
                jobj = HSD_JObjGetNext(HSD_JObjGetParent(jobj));
                tree_depth--;
                break;
            }

            jobj = HSD_JObjGetParent(jobj);
            tree_depth--;
        }
    }

    fp->dobj_list.count = dobj_count;

    if (part != ftPartsTable[fp->kind]->parts_num) {
        HSD_ASSERTREPORT(546, 0, "fighter parts num not match! player %d\n",
                         fp->player_id);
    }
}

void ftParts_8007462C(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);
    int i = 0;
    HSD_JObj* jobj = fp->x8AC_animSkeleton;

    while (jobj != NULL) {
        if (ftParts_8007506C(fp->kind, i) != 0) {
            fp->parts[i].x4_jobj2 = NULL;
            i++;
            continue;
        }

        fp->parts[i].x4_jobj2 = jobj;
        i++;
        if (!(HSD_JObjGetFlags(jobj) & JOBJ_INSTANCE) &&
            HSD_JObjGetChild(jobj) != NULL)
        {
            jobj = HSD_JObjGetChild(jobj);
            continue;
        }
        if (HSD_JObjGetNext(jobj) != NULL) {
            jobj = HSD_JObjGetNext(jobj);
            continue;
        }
        while (true) {
            if (HSD_JObjGetParent(jobj) == NULL) {
                jobj = NULL;
                break;
            }
            if (HSD_JObjGetNext(HSD_JObjGetParent(jobj)) != NULL) {
                jobj = HSD_JObjGetNext(HSD_JObjGetParent(jobj));
                break;
            }
            jobj = HSD_JObjGetParent(jobj);
        }
    }
    if (i != ftPartsTable[fp->kind]->parts_num) {
        HSD_ASSERTREPORT(593, 0, "fighter parts num not match! player %d\n",
                         fp->player_id);
    }
}

HSD_JObj* ftParts_8007482C(HSD_Joint* joint)
{
    HSD_JObj* jobj;
    HSD_JObjSetDefaultClass(HSD_CLASS_INFO(&ftIntpJObj));
    jobj = HSD_JObjLoadJoint(joint);
    HSD_JObjSetDefaultClass(NULL);
    return jobj;
}

void ftParts_8007487C(FtPartsDesc* desc, FtPartsVis* vis, u32 costume_id,
                      DObjList* arg3, DObjList* arg4)
{
#ifdef MSL_CORE_HOSTED
    int i;

    // The visibility tables below address DObjs and only control rendered
    // costume/model variants. Preserve the source-owned model bookkeeping;
    // gameplay joints were already published by ftParts_SetupParts.
    // refs/melee/src/melee/ft/ftparts.c::ftParts_8007487C
    vis->model_num = desc->model_num;
    for (i = 0; i < 5; i++) {
        vis->xC[i] = NULL;
        vis->cleared[i] = false;
    }
#else
    void*(*vis_table)[4];
    PAD_STACK(0x8);

    vis_table = desc->vis_table;
    vis->model_num = desc->model_num;
    if (vis->model_num > 11) {
        HSD_ASSERTREPORT(627, 0, "fighter parts model num over!\n");
    }

    vis->xC[0] =
        vis_table[costume_id][0] ? vis_table[costume_id][0] : vis_table[0][0];
    vis->xC[1] =
        vis_table[costume_id][1] ? vis_table[costume_id][1] : vis_table[0][1];
    vis->xC[2] =
        vis_table[costume_id][2] ? vis_table[costume_id][2] : vis_table[0][2];
    vis->xC[3] =
        vis_table[costume_id][3] ? vis_table[costume_id][3] : vis_table[0][3];
    vis->xC[4] = 0;
    vis->cleared[0] = true;
    vis->cleared[1] = true;
    vis->cleared[2] = true;
    vis->cleared[3] = true;
    vis->cleared[4] = true;
    ftParts_80074D7C(vis, 0, arg3);
    ftParts_80074D7C(vis, 1, arg3);
    ftParts_80074D7C(vis, 2, arg4);
    ftParts_80074D7C(vis, 3, arg3);
    ftParts_80074D7C(vis, 4, arg3);
#endif
}

void ftParts_800749CC(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);
    int i;

    ftParts_8007487C(&fp->ft_data->x8->x0, &fp->x5AC, fp->x619_costume_id,
                     &fp->dobj_list, &fp->x203C);
    for (i = 0; i < fp->x5AC.model_num; i++) {
        fp->x5F4_arr[i].prev = -1;
    }
    ftParts_80074ACC(gobj);
}

void ftParts_80074A4C(Fighter_GObj* gobj, int model_idx, int val)
{
    Fighter* fp = GET_FIGHTER(gobj);
    fp->x5F4_arr[model_idx].prev = val;
    fp->x221D_b2 = true;
}

int ftParts_80074A74(Fighter_GObj* gobj, int model_idx)
{
    Fighter* fp = GET_FIGHTER(gobj);
    return fp->x5F4_arr[model_idx].prev;
}

void ftParts_80074A8C(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);
    int i;

    for (i = 0; i < fp->x5AC.model_num; i++) {
        fp->x5F4_arr[i].idx = fp->x5F4_arr[i].prev;
    }
    fp->x221D_b2 = false;
}

void ftParts_80074ACC(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);
    int i;

    for (i = 0; i < fp->x5AC.model_num; i++) {
        fp->x5F4_arr[i].idx = -1;
    }
    fp->x221D_b2 = false;
}

void ftParts_80074B0C(Fighter_GObj* gobj, int model_idx, int val)
{
    Fighter* fp = GET_FIGHTER(gobj);
    if (val != fp->x5F4_arr[model_idx].idx) {
        fp->x5F4_arr[model_idx].idx = val;
        fp->x221D_b2 = true;
        ftParts_80074D7C(&fp->x5AC, 0, &fp->dobj_list);
    }
}

void ftParts_80074B6C(Fighter* fp, FtPartsVis* vis, int idx,
                      DObjList* dobj_list)
{
    FtPartsVisLookup* lookup = vis->xC[idx]; // r4
    if (lookup != NULL && !vis->cleared[idx]) {
        int i; // r26
        for (i = 0; i < vis->model_num; i++) {
            int r25 = (int) fp->x5F4_arr[i].idx; // r25
            int j;                               // r24
            for (j = 0; j < lookup[i].x0; j++) {
                TempS* r27 = &lookup[i].x4[j]; // r27
                u8* r0 = r27->x4;              // r0
                if (j == r25) {
                    int k; // r20
                    for (k = 0; k < r27->x0; k++) {
                        HSD_DObjClearFlags(dobj_list->data[r0[k]], 1);
                    }
                } else {
                    int k; // r20
                    for (k = 0; k < r27->x0; k++) {
                        HSD_DObjSetFlags(dobj_list->data[r0[k]], 1);
                    }
                }
            }
            vis->cleared[idx] = 1;
        }
    }
}

void ftParts_80074CA0(FtPartsVis* vis, int idx, DObjList* dobj_list)
{
    FtPartsVisLookup* lookup = vis->xC[idx]; // r0
    if (lookup != NULL && !vis->cleared[idx]) {
        int i; // r24
        for (i = 0; i < vis->model_num; i++) {
            int j; // r23
            for (j = 0; j < lookup[i].x0; j++) {
                TempS* r26; // r26
                int k;      // r22
                u8* r29;    // r29
                r26 = &lookup[i].x4[j];
                r29 = r26->x4;
                for (k = 0; k < r26->x0; k++) {
                    HSD_DObjClearFlags(dobj_list->data[r29[k]], 1);
                }
            }
        }
        vis->cleared[idx] = true;
    }
}

void ftParts_80074D7C(FtPartsVis* vis, int idx, DObjList* dobj_list)
{
    FtPartsVisLookup* lookup = vis->xC[idx]; // r0
    if (lookup != NULL && vis->cleared[idx]) {
        int i; // r24
        for (i = 0; i < vis->model_num; i++) {
            int j; // r23
            for (j = 0; j < lookup[i].x0; j++) {
                TempS* r26; // r26
                int k;      // r22
                u8* r29;    // r29
                r26 = &lookup[i].x4[j];
                r29 = r26->x4;
                for (k = 0; k < r26->x0; k++) {
                    HSD_DObjSetFlags(dobj_list->data[r29[k]], 1);
                }
            }
        }
        vis->cleared[idx] = false;
    }
}

void ftParts_80074E58(Fighter* fp)
{
    int i;

    fp->parts = HSD_ObjAlloc(&fighter_parts_alloc_data);
    fp->dobj_list.data = HSD_ObjAlloc(&fighter_dobj_list_alloc_data);

    for (i = 0; i < ftPartsTable[fp->kind]->parts_num; i++) {
        fp->parts[i].flags8 = 0;
        fp->parts[i].flagsC = 0;
    }

    fp->parts[0].flags_b3 = true;
    fp->parts[ftParts_GetBoneIndex(fp, FtPart_TransN)].flags_b3 = true;
    fp->parts[ftParts_GetBoneIndex(fp, FtPart_XRotN)].flags_b3 = true;
    fp->parts[ftParts_GetBoneIndex(fp, FtPart_YRotN)].flags_b3 = true;
    fp->parts[ftParts_GetBoneIndex(fp, FtPart_HipN)].flags_b3 = true;
    fp->parts[ftParts_GetBoneIndex(fp, FtPart_TransN2)].flags_b3 = true;
    fp->parts[ftParts_GetBoneIndex(fp, FtPart_TransN)].flags_b4 = true;
    fp->parts[ftParts_GetBoneIndex(fp, 0x35)].flags_b4 = true;
}

Fighter_Part ftParts_GetBoneIndex(Fighter* fp, Fighter_Part part)
{
    return ftPartsTable[fp->kind]->part_to_joint[part];
}

int ftPartsRemap(size_t to_table_idx, size_t from_table_idx, size_t joint_idx)
{
    FighterPartsTable* from_table = ftPartsTable[from_table_idx];
    if (joint_idx < from_table->parts_num) {
        size_t part_idx = from_table->joint_to_part[joint_idx];
        if (part_idx != FTPART_INVALID) {
            return ftPartsTable[to_table_idx]->part_to_joint[part_idx];
        }
    }
    return FTPART_INVALID;
}

u32 ftParts_8007506C(enum FighterKind ftkind, int part)
{
#if defined(MSL_CORE_NATIVE) && !defined(MSL_CORE_WASM)
    if ((u32) ftkind < FTKIND_MAX && (u32) part <= UINT8_MAX) {
        return msl_bound.source_game_data->fighter
            .part_flags[ftkind][part];
    }
    return 0;
#else
    struct Fighter_804D6540_x0_t* var_r3;
    int i;
    struct Fighter_804D6540_t* temp_r3;

    temp_r3 = Fighter_804D6540[ftkind];
    if (temp_r3 != NULL && temp_r3->x4 != 0) {
        var_r3 = temp_r3->x0;
        for (i = 0; i < temp_r3->x4; i++, var_r3++) {
            if (var_r3->x0 == part) {
                return 1 << i;
            }
        }
    }
    return 0;
#endif
}

void ftParts_800750C8(Fighter* fp, enum_t arg1, bool arg2)
{
    if (arg1 == 2) {
        if (arg2) {
            ftParts_80074B6C(fp, &fp->x5AC, 2, &fp->x203C);
        } else {
            ftParts_80074D7C(&fp->x5AC, 2, &fp->x203C);
        }
        if (ftData_UnkIntBoolFunc0.model_events[fp->kind] != NULL) {
            ftData_UnkIntBoolFunc0.model_events[fp->kind](fp, 2, arg2);
        }
        if (arg2) {
            ftParts_80074B6C(fp, &fp->x5AC, 3, &fp->dobj_list);
        } else {
            ftParts_80074D7C(&fp->x5AC, 3, &fp->dobj_list);
        }
        if (ftData_UnkIntBoolFunc0.model_events[fp->kind] != NULL) {
            ftData_UnkIntBoolFunc0.model_events[fp->kind](fp, 3, arg2);
        }
    } else {
        if (arg2) {
            ftParts_80074B6C(fp, &fp->x5AC, arg1, &fp->dobj_list);
        } else {
            ftParts_80074D7C(&fp->x5AC, arg1, &fp->dobj_list);
        }
        if (ftData_UnkIntBoolFunc0.model_events[fp->kind] != NULL) {
            ftData_UnkIntBoolFunc0.model_events[fp->kind](fp, arg1, arg2);
        }
    }
}

HSD_TObj* ftParts_80075240(DObjList* arg0, int n)
{
    int tobj_i;
    int i;

    HSD_MObj* mobj;
    HSD_TObj* tobj;
    HSD_DObj* dobj;

    PAD_STACK(4);

    tobj_i = 0;

    for (i = 0; i < (int) arg0->count; i++) {
        dobj = arg0->data[i];
        if (dobj != NULL) {
            mobj = dobj != NULL ? dobj->mobj : NULL;
            if (mobj != NULL) {
                tobj = HSD_MObjGetTObj(mobj);
                while (true) {
                    if (tobj == NULL) {
                        break;
                    }
                    if (tobj_i == n) {
                        return tobj;
                    }
                    tobj_i++;
                    tobj = HSD_TObjGetNext(tobj);
                }
            }
        }
    }
    HSD_ASSERTREPORT(948, 0, "can't find tobj!\n");
}

/**
 * Inserts a new jobj relative to a root jobj, with the location specified by
 * the first argument.
 */
void ftParts_80075304(u8 type, HSD_JObj* root, HSD_JObj* new_jobj)
{
    switch (type) {
    case 0:
        /**
         * If type is 0, the new jobj is inserted as a child of the root,
         * and children of the root become children of the new jobj.
         */
        {
            HSD_JObj* child;
            if (root == NULL) {
                child = NULL;
            } else {
                child = root->child;
            }
            new_jobj->child = child;
            new_jobj->parent = root;
            root->child = new_jobj;
            if (child != NULL) {
                child->parent = new_jobj;
            }
            break;
        }
    case 1:
        /**
         * If type is 1, the new jobj is inserted as a child of the root,
         * alongside any existing children of the root.
         */
        {
            HSD_JObj* child;
            if (root == NULL) {
                child = NULL;
            } else {
                child = root->child;
            }
            new_jobj->next = child;
            new_jobj->parent = root;
            root->child = new_jobj;
            break;
        }
    case 2:
        /**
         * If type is 2, the new jobj is inserted as a sibling of the root.
         * Existing siblings of the root become children of the new jobj.
         */
        {
            HSD_JObj* next;
            if (root == NULL) {
                next = NULL;
            } else {
                next = root->next;
            }
            new_jobj->child = next;
            new_jobj->parent = root->parent;
            root->next = new_jobj;
            break;
        }
    case 3:
        /**
         * If type is 3, the new jobj is inserted as a sibling of the root,
         * alongside any existing siblings.
         */
        {
            HSD_JObj* next;
            if (root == NULL) {
                next = NULL;
            } else {
                next = root->next;
            }
            new_jobj->next = next;
            new_jobj->parent = root->parent;
            root->next = new_jobj;
            break;
        }
    }
}

void ftParts_800753D4(Fighter* arg0, struct Fighter_804D6540_x0_t* arg1,
                      HSD_Joint* arg2)
{
    HSD_Joint* sp6C;
#ifndef MSL_CORE_HOSTED
    HSD_Joint sp2C;
#else
    bool from_reserve = false;
#endif

    HSD_JObj* temp_r31;
    HSD_JObj* temp_r30;
    int i;
    u32 tree_depth;
    int dobj_index;

    sp6C = arg2;
    if (arg1->x3 != 0xFF) {
        s32 depth = 0;
        for (i = 0; i < arg1->x3; i++) {
            ftAnim_GetNextJointInTree(&sp6C, &depth);
        }
    }
#ifdef MSL_CORE_HOSTED
    {
        // The retail stack copy gives both accessory loads one temporary
        // pointer key. Hosted HSD ids must survive copy/save/restore, so
        // materialize the isolated single-joint copy in the Match arena at
        // fighter construction; its offset identity relocates with the
        // match, and both loads share it exactly as retail's stack key does.
        // refs/melee/src/melee/ft/ftparts.c::ftParts_800753D4
        // Kirby's copy hats with costume-specific models load their accessory
        // during play; the sealed arena hands those loads a joint from the
        // reserve made at construction (runtime/scalar.c).
        HSD_Joint* iso = msl_kirby_iso_joint_take();
        from_reserve = iso != NULL;
        if (iso == NULL) {
            iso = HSD_MemAlloc(sizeof(*iso));
        }
        *iso = *sp6C;
        iso->next = 0;
        iso->child = 0;
        temp_r30 = ftParts_8007482C(iso);
        temp_r31 = ftParts_8007482C(iso);
    }
#else
    sp2C = *sp6C;
    sp2C.next = 0;
    sp2C.child = 0;

    temp_r30 = ftParts_8007482C(&sp2C);
    temp_r31 = ftParts_8007482C(&sp2C);
#endif

    ftParts_80075304(arg1->x2, arg0->parts[arg1->x1].joint, temp_r30);
    ftParts_80075304(arg1->x2, arg0->parts[arg1->x1].x4_jobj2, temp_r31);
#ifdef MSL_CORE_NATIVE
    if (from_reserve) {
        // Kirby's copy-hat accessories (Jigglypuff, Mewtwo, Falco) load
        // mid-match. No gameplay owner reads their parts (the copies spawn
        // from Kirby's own parts 0/6/12/39/44), and the pose array is shared
        // by every player with live preorder/ECB indices, so keep them out
        // of it like masked parts: cold in the JObj tree, never animated.
        temp_r30->flags |= JOBJ_MSL_GAMEPLAY_COLD;
        temp_r31->flags |= JOBJ_MSL_GAMEPLAY_COLD;
    } else {
        msl_fighter_pose_insert_joint(temp_r30);
        msl_fighter_pose_insert_joint(temp_r31);
#ifdef MSL_CORE_WASM
        msl_fighter_pose_bind_part(temp_r30, arg1->x0);
#endif
    }
#endif

    tree_depth = arg0->parts[arg1->x1].xC;
    if (arg1->x2 == 0 || arg1->x2 == 1) {
        tree_depth++;
    }
    dobj_index = 0;
    ftParts_80074194(arg0, &arg0->parts[arg1->x0], temp_r30, &dobj_index,
                     tree_depth);

    arg0->parts[arg1->x0].x4_jobj2 = temp_r31;
    arg0->parts[arg1->x0].flags_b2 = true;
}

void ftParts_800755E8(Fighter* fp, u8* arg1)
{
    FighterBone* bone = &fp->parts[*arg1];
#ifdef MSL_CORE_NATIVE
    // ftParts_800753D4 registered both accessory JObjs with the compact pose
    // (their aobj slot holds the pose node); erase them before the HSD
    // release would treat that node as an AObj.
    msl_fighter_pose_erase_joint(bone->joint);
    msl_fighter_pose_erase_joint(bone->x4_jobj2);
#endif
    HSD_JObjRemove(bone->joint);
    HSD_JObjRemove(bone->x4_jobj2);
    bone->joint = NULL;
    bone->x4_jobj2 = NULL;
    bone->flags_b1 = false;
    bone->flags_b2 = false;
}

void ftParts_80075650(Fighter_GObj* arg0, HSD_JObj* jobj, DObjList* arg2)
{
    s32 var_r30;
    HSD_DObj* dobj;

    HSD_DObj* var_r0;
    HSD_MObj* temp_r0;

    PAD_STACK(8);

    var_r30 = 0;
    while (jobj != NULL) {
        dobj = HSD_JObjGetDObj(jobj);
        while (true) {
            if (dobj == NULL) {
                break;
            }
            if (var_r30 >= 0x20) {
                HSD_ASSERTREPORT(1063, 0,
                                 "fighter parts model dobj num over!\n");
            }
            arg2->data[var_r30] = dobj;
            temp_r0 = dobj->mobj;
            if (temp_r0 != NULL) {
                hsdChangeClass(temp_r0, &ftMObj);
            }
            if (dobj != NULL) {
                var_r0 = dobj->next;
            } else {
                var_r0 = NULL;
            }
            dobj = var_r0;
            var_r30 += 1;
        }
        if (!(HSD_JObjGetFlags(jobj) & JOBJ_INSTANCE) &&
            HSD_JObjGetChild(jobj) != NULL)
        {
            jobj = HSD_JObjGetChild(jobj);
        } else {
            if (HSD_JObjGetNext(jobj) != NULL) {
                jobj = HSD_JObjGetNext(jobj);
            } else {
                while (true) {
                    if (HSD_JObjGetParent(jobj) == NULL) {
                        jobj = NULL;
                        break;
                    }
                    if (HSD_JObjGetNext(HSD_JObjGetParent(jobj)) != NULL) {
                        jobj = HSD_JObjGetNext(HSD_JObjGetParent(jobj));
                        break;
                    }
                    jobj = HSD_JObjGetParent(jobj);
                }
            }
        }
    }
}

void ftParts_JObjSetRotation(HSD_JObj* jobj, Vec4* quat)
{
    HSD_JObjSetRotation(jobj, quat);
    HSD_JObjClearFlags(jobj, JOBJ_USE_QUATERNION);
}

void ftPartSetRotX(Fighter* fp, int part_idx, f32 rotate_x)
{
    HSD_JObj* jobj = fp->parts[part_idx].joint;
    if (HSD_JObjGetFlags(jobj) & JOBJ_USE_QUATERNION) {
        HSD_JObj* jobj2 = fp->parts[part_idx].x4_jobj2;
        if (HSD_JObjGetFlags(jobj2) & JOBJ_USE_QUATERNION) {
            HSD_ASSERTREPORT(1120, 0, "cant set fighter rot x!\n");
        }
        HSD_JObjSetRotationX(jobj2, rotate_x);
    } else {
        HSD_JObjSetRotationX(jobj, rotate_x);
    }
}

void ftPartSetRotY(Fighter* fp, int part_idx, f32 rotate_y)
{
    HSD_JObj* jobj = fp->parts[part_idx].joint;
    if (HSD_JObjGetFlags(jobj) & JOBJ_USE_QUATERNION) {
        HSD_JObj* jobj2 = fp->parts[part_idx].x4_jobj2;
        if (HSD_JObjGetFlags(jobj2) & JOBJ_USE_QUATERNION) {
            HSD_ASSERTREPORT(1139, 0, "cant set fighter rot y!\n");
        }
        HSD_JObjSetRotationY(jobj2, rotate_y);
    } else {
        HSD_JObjSetRotationY(jobj, rotate_y);
    }
}

void ftPartSetRotZ(Fighter* arg0, int part_idx, f32 rotate_z)
{
    HSD_JObj* jobj;
    HSD_JObj* jobj2;

    jobj = arg0->parts[part_idx].joint;
    if (HSD_JObjGetFlags(jobj) & JOBJ_USE_QUATERNION) {
        jobj2 = arg0->parts[part_idx].x4_jobj2;
        if (HSD_JObjGetFlags(jobj2) & JOBJ_USE_QUATERNION) {
            HSD_ASSERTREPORT(1158, 0, "cant set fighter rot z!\n");
        }
        HSD_JObjSetRotationZ(jobj2, rotate_z);
    } else {
        HSD_JObjSetRotationZ(jobj, rotate_z);
    }
}

f32 ftPartGetRotX(Fighter* fp, int part_idx)
{
    HSD_JObj* jobj = fp->parts[part_idx].joint;
    if (HSD_JObjGetFlags(jobj) & JOBJ_USE_QUATERNION) {
        HSD_JObj* jobj = fp->parts[part_idx].x4_jobj2;
        if (HSD_JObjGetFlags(jobj) & JOBJ_USE_QUATERNION) {
            HSD_ASSERTREPORT(1177, 0, "cant get fighter rot x!\n");
        }
        return HSD_JObjGetRotationX(jobj);
    }
    return HSD_JObjGetRotationX(jobj);
}

f32 ftPartGetRotZ(Fighter* fp, int part_idx)
{
    HSD_JObj* jobj = fp->parts[part_idx].joint;
    if (HSD_JObjGetFlags(jobj) & JOBJ_USE_QUATERNION) {
        HSD_JObj* jobj = fp->parts[part_idx].x4_jobj2;
        if (HSD_JObjGetFlags(jobj) & JOBJ_USE_QUATERNION) {
            HSD_ASSERTREPORT(1196, 0, "cant get fighter rot y!\n");
        }
        return HSD_JObjGetRotationY(jobj);
    }
    return HSD_JObjGetRotationY(jobj);
}

static char* ftParts_803C0BEC = "cant get fighter rot z!\n";
