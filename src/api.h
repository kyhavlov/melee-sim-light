#ifndef MSL_API_H
#define MSL_API_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(MSL_CORE_SHARED) && defined(__GNUC__)
#define MSL_API __attribute__((visibility("default")))
#else
#define MSL_API
#endif

enum {
  MSL_MAX_PLAYERS = 4,
  MSL_MAX_ITEMS = 15,
  MSL_CHECKPOINT_PAGE_SIZE = 4096,
  MSL_NO_WINNER = -1,
};

typedef struct MslBatch MslBatch;

typedef enum MslResult {
  MSL_OK = 0,
  MSL_INVALID_ARGUMENT = 1,
  MSL_OUT_OF_MEMORY = 2,
  MSL_INVALID_STATE = 3,
  MSL_INCOMPATIBLE = 4,
} MslResult;

typedef enum MslCharacter {
  MSL_CHARACTER_MARIO = 0,
  MSL_CHARACTER_FOX = 1,
  MSL_CHARACTER_MEWTWO = 16,
  MSL_CHARACTER_GAMEWATCH = 24,
  MSL_CHARACTER_CAPTAIN_FALCON = 2,
  MSL_CHARACTER_DONKEY_KONG = 3,
  MSL_CHARACTER_GANONDORF = 25,
  MSL_CHARACTER_YOSHI = 14,
  MSL_CHARACTER_BOWSER = 5,
  MSL_CHARACTER_SHEIK = 7,
  MSL_CHARACTER_PEACH = 9,
  MSL_CHARACTER_ICE_CLIMBERS = 10,
  MSL_CHARACTER_PIKACHU = 12,
  MSL_CHARACTER_PICHU = 23,
  MSL_CHARACTER_KIRBY = 4,
  MSL_CHARACTER_SAMUS = 13,
  MSL_CHARACTER_NESS = 8,
  MSL_CHARACTER_LINK = 6,
  MSL_CHARACTER_YOUNG_LINK = 20,
  MSL_CHARACTER_JIGGLYPUFF = 15,
  MSL_CHARACTER_LUIGI = 17,
  MSL_CHARACTER_DRMARIO = 21,
  MSL_CHARACTER_MARTH = 18,
  MSL_CHARACTER_ROY = 26,
  MSL_CHARACTER_ZELDA = 19,
  MSL_CHARACTER_FALCO = 22,
} MslCharacter;

typedef enum MslStage {
  MSL_STAGE_FOUNTAIN_OF_DREAMS = 2,
  MSL_STAGE_POKEMON_STADIUM = 3,
  MSL_STAGE_YOSHIS_STORY = 8,
  MSL_STAGE_DREAM_LAND_N64 = 28,
  MSL_STAGE_BATTLEFIELD = 31,
  MSL_STAGE_FINAL_DESTINATION = 32,
} MslStage;

typedef enum MslWhispyBlowDirection {
  MSL_WHISPY_NONE = 0,
  MSL_WHISPY_LEFT = 1,
  MSL_WHISPY_RIGHT = 2,
} MslWhispyBlowDirection;

typedef enum MslButton {
  MSL_BUTTON_D_DOWN = 0x0004,
  MSL_BUTTON_D_UP = 0x0008,
  MSL_BUTTON_Z = 0x0010,
  MSL_BUTTON_R = 0x0020,
  MSL_BUTTON_L = 0x0040,
  MSL_BUTTON_A = 0x0100,
  MSL_BUTTON_B = 0x0200,
  MSL_BUTTON_X = 0x0400,
  MSL_BUTTON_Y = 0x0800,
  MSL_BUTTON_START = 0x1000,
} MslButton;

typedef enum MslFacing {
  MSL_FACING_LEFT = -1,
  MSL_FACING_AUTO = 0,
  MSL_FACING_RIGHT = 1,
} MslFacing;

typedef enum MslTeamRelation {
  MSL_TEAM_SELF = 0,
  MSL_TEAM_ALLY = 1,
  MSL_TEAM_OPPONENT = 2,
} MslTeamRelation;

enum {
  MSL_TEAM_AUTO = -1,
  MSL_CONTROLLER_PORT_AUTO = -1,
};

typedef enum MslWobbling {
  MSL_WOBBLING_DEFAULT = 0,
  MSL_WOBBLING_ALLOW = 1,
  MSL_WOBBLING_PREVENT = 2,
} MslWobbling;

typedef struct MslPlayerConfig {
  uint8_t character;
  int8_t team;
  int8_t facing;
  int8_t controller_port;
  uint8_t costume;
  uint8_t handicap;
  uint8_t start_percent; /* Initial damage, 0..150; zero on later stock respawns. */
} MslPlayerConfig;

typedef struct MslMatchConfig {
  uint32_t stage;
  uint32_t random_seed;
  int32_t max_frame; /* Absolute cutoff, 28800 by default. -1 disables the clock. */
  float damage_ratio;
  uint8_t num_players;
  uint8_t is_teams;
  uint8_t friendly_fire;
  uint8_t stocks;
  uint8_t viewpoint_player;
  uint8_t ucf_cardinals;
  MslPlayerConfig players[MSL_MAX_PLAYERS];
  uint8_t allow_wobbling;
  uint8_t stadium_transformations;
} MslMatchConfig;

typedef struct MslInputPlayer {
  uint16_t buttons;
  int8_t main_x;
  int8_t main_y;
  int8_t c_x;
  int8_t c_y;
  uint8_t l;
  uint8_t r;
} MslInputPlayer;

typedef struct MslInput {
  MslInputPlayer players[MSL_MAX_PLAYERS];
} MslInput;

typedef struct MslItem {
  uint8_t exists;
  uint8_t state;
  uint16_t type;
  int8_t owner;
  uint8_t _pad0;
  uint16_t instance_id;
  uint16_t attack_id;
  uint16_t attack_instance;
  float direction;
  float vel_x;
  float vel_y;
  float pos_x;
  float pos_y;
  uint16_t damage;
  uint16_t _pad1;
  float timer;
  uint32_t spawn_id;
  uint8_t misc0;
  uint8_t misc1;
  uint8_t misc2;
  uint8_t misc3;
} MslItem;

// MslObservationStored.spent uses Slippi's Post-Frame flag assignments.
enum {
  MSL_SPENT_NEUTRAL_LIFT = 1 << 0,
  MSL_SPENT_SIDE_LIFT = 1 << 1,
  MSL_SPENT_DOWN_LIFT = 1 << 2,
  MSL_SPENT_FLOAT = 1 << 3,
  MSL_SPENT_TETHER = 1 << 4,
  MSL_SPENT_AIR_ITEM_CATCH = 1 << 5,
};

// Slippi 3.20's fighter state from the Post-Frame update. An absent fighter
// has a zero record. Multi-byte values in the observation are little-endian.
typedef struct MslObservationStored {
  uint8_t charge;
  uint8_t spent;
  uint8_t wall_jumps;
  // Kirby's internal copy ID (Kirby's own ID means no copy), or Game &
  // Watch's Judge history (most recent in the low nibble, 0 = hammer 1).
  uint8_t character_byte;
  union {
    float character_value;    // Fire Breath fuel or Peach's float timer.
    int32_t oil_panic_damage; // Game & Watch only.
  };
} MslObservationStored;

enum {
  MSL_STATE_FLAGS_BYTES = 5,
};

// Slippi Post-Frame masks, indexed by byte in state_flags.
enum {
  // state_flags[0], Fighter 0x2218
  MSL_STATE0_ALLOW_INTERRUPT = 0x80,
  MSL_STATE0_REFLECT = 0x10,
  MSL_STATE0_REFLECT_KEEPS_OWNER = 0x08,
  MSL_STATE0_ABSORB = 0x02,
  // state_flags[1], Fighter 0x221A
  MSL_STATE1_HITLAG = 0x20,
  MSL_STATE1_DEFENDER_HITLAG = 0x10,
  MSL_STATE1_FAST_FALL = 0x08,
  MSL_STATE1_SUBACTION_INVULNERABLE = 0x04,
  // state_flags[2], Fighter 0x221B
  MSL_STATE2_SHIELD = 0x80,
  MSL_STATE2_HOLDING = 0x04,
  // state_flags[3], Fighter 0x221C
  MSL_STATE3_POWERSHIELD = 0x20,
  MSL_STATE3_DETECTION_ON_SHIELD = 0x04,
  MSL_STATE3_HITSTUN = 0x02,
  // state_flags[4], Fighter 0x221F
  MSL_STATE4_OFFSCREEN = 0x80,
  MSL_STATE4_DEAD = 0x40,
  MSL_STATE4_INACTIVE = 0x10,
  MSL_STATE4_FOLLOWER = 0x08,
  MSL_STATE4_CLOAK = 0x02,
};

typedef enum MslLCancel {
  MSL_L_CANCEL_NONE = 0,
  MSL_L_CANCEL_HIT = 1,
  MSL_L_CANCEL_MISSED = 2,
} MslLCancel;

typedef struct MslObservationPlayer {
  uint8_t present; /* Fighter is awake; roster metadata remains when absent. */
  uint8_t source_player; /* UINT8_MAX for unused roster slots. */
  uint8_t team_relation;
  uint8_t team_id;
  float pos_x;
  float pos_y;
  float speed_air_x_self;
  float speed_ground_x_self;
  float speed_y_self;
  float speed_x_attack;
  float speed_y_attack;
  float percent;
  float shield_hp;
  uint16_t action_id;
  int16_t action_frame;
  uint16_t hitlag;
  uint16_t hitstun;
  uint8_t char_id;
  uint8_t stocks;
  uint8_t facing;
  uint8_t on_ground;
  uint8_t jumps_left;
  uint8_t hurtbox_state;
  uint8_t invulnerable;
  uint8_t l_cancel; /* MSL_L_CANCEL_* */
  uint16_t ground_id;
  uint8_t last_attack_landed;
  uint8_t state_flags[MSL_STATE_FLAGS_BYTES];
  MslObservationStored stored;
  uint32_t ledge_grabs; /* Leader's cumulative CliffCatch entries, including prior stocks. */
} MslObservationPlayer;

typedef struct MslObservationRandall {
  uint8_t exists;
  uint8_t _pad0;
  uint16_t phase_offset;
  float x;
  float y;
} MslObservationRandall;

typedef struct MslObservationFodPlatforms {
  float left;
  float right;
} MslObservationFodPlatforms;

typedef struct MslObservationStage {
  MslObservationRandall randall;
  MslObservationFodPlatforms fod_platforms;
  uint8_t whispy; // MSL_WHISPY_*; NONE outside Dream Land.
  uint8_t _pad0[3];
} MslObservationStage;

typedef struct MslObservation {
  int32_t frame_id;
  uint32_t frame_pre_random_seed;
  uint32_t stage_id;
  uint8_t num_players;
  uint8_t viewpoint_player;
  uint8_t is_teams;
  uint8_t _pad0;
  MslObservationStage stage;
  MslObservationPlayer slots[MSL_MAX_PLAYERS];
  MslItem items[MSL_MAX_ITEMS];
  // Ice Climbers' Nana: followers[k] is the follower of the player in
  // slots[k], present only while Slippi would record a follower row for her
  // (awake, including her death animation; not while asleep before Rebirth).
  MslObservationPlayer followers[MSL_MAX_PLAYERS];
  float match_time; /* Elapsed fraction of match clock; -1 for unlimited. */
} MslObservation;

typedef struct MslTerminal {
  int32_t frame_id;
  uint32_t stage_id;
  uint8_t done;
  uint8_t match_ended;
  uint8_t stockout;
  uint8_t max_frame_reached;
  uint8_t alive_count;
  uint8_t alive_team_count;
  uint8_t team_alive_mask;
  uint8_t truncated; /* External cutoff, distinct from the match result. */
} MslTerminal;

// Check before binding any array entry points.
enum { MSL_ABI_VERSION = 6 };
MSL_API uint32_t msl_abi_version(void);

MSL_API const char* msl_result_string(MslResult result);
MSL_API MslMatchConfig msl_match_config_default(void);

// Immutable game data is loaded once per process, on the first
// msl_batch_create or msl_game_data_acquire, and shared by every batch; a
// process holds a single data root. Acquire it ahead of time to pay the load
// once for processes forked afterwards, which then share its pages
// copy-on-write. Each acquire is balanced by a release; the data is freed
// when no batch or acquire holds it.
MSL_API MslResult msl_game_data_acquire(const char* data_root);
MSL_API void msl_game_data_release(void);
MSL_API uint32_t msl_game_data_references(void);

// Different batches may be used concurrently, including creation/destruction.
// Synchronize access to each batch (both batches for copy) and caller buffers.
// data_root is the extraction root or its raw/ directory.
MSL_API MslResult msl_batch_create(const char* data_root, uint32_t batch_size,
                                   MslBatch** out_batch);
MSL_API void msl_batch_destroy(MslBatch* batch);
MSL_API uint32_t msl_batch_size(const MslBatch* batch);

// Version all calls that read or write the public observation layout.
#define msl_batch_reset msl_batch_reset_v6
#define msl_batch_step msl_batch_step_v6
#define msl_batch_step_window msl_batch_step_window_v6
#define msl_batch_step_window_ex msl_batch_step_window_ex_v6
#define msl_batch_step_and_reset msl_batch_step_and_reset_v6
#define msl_batch_step_masked msl_batch_step_masked_v6
#define msl_batch_observe msl_batch_observe_v6
#define msl_match_winner msl_match_winner_v6

// Optional tournament scoring. Returns team_id in teams, source_player
// otherwise, or MSL_NO_WINNER for a tie or unfinished match.
MSL_API int msl_match_winner(const MslObservation* observation, const MslTerminal* terminal);

// A NULL reset mask resets every environment; otherwise nonzero bytes select.
MSL_API MslResult msl_batch_reset(MslBatch* batch, const MslMatchConfig configs[],
                                  const uint8_t reset_mask[], MslObservation observations[]);
MSL_API MslResult msl_batch_step(MslBatch* batch, const MslInput inputs[],
                                 MslObservation observations[], MslTerminal terminals[]);
// Advance every environment for frame_count consecutive frames (at least one).
// Each buffer has frame_count * batch_size entries in time-major order.
// Entry t * batch_size + env holds that frame's input or post-step output.
// Use disjoint buffers. Equivalent to frame_count calls to msl_batch_step,
// including repeated final outputs after a match ends inside the window.
MSL_API MslResult msl_batch_step_window(MslBatch* batch, uint32_t frame_count,
                                        const MslInput inputs[], MslObservation observations[],
                                        MslTerminal terminals[]);
// Finished matches retain their final frame until reset or restore.
// A NULL step mask steps every environment; otherwise nonzero bytes select.
// Every environment is observed regardless of the mask, so unstepped matches
// republish their current state (e.g. a fresh post-reset entry frame).
MSL_API MslResult msl_batch_step_masked(MslBatch* batch, const MslInput inputs[],
                                        const uint8_t step_mask[],
                                        MslObservation observations[], MslTerminal terminals[]);
// A step mask and resetting flags have frame_count * batch_size rows.
// Pass both configs (one per match) and resetting for automatic resets,
// or NULL for both to keep terminal matches frozen. On the frame after
// a terminal, reset takes precedence over the mask and ignores the input.
MSL_API MslResult msl_batch_step_window_ex(
    MslBatch* batch, uint32_t frame_count, const MslMatchConfig configs[],
    const MslInput inputs[], const uint8_t step_mask[],
    MslObservation observations[], MslTerminal terminals[], uint8_t resetting[]);
MSL_API MslResult msl_batch_step_and_reset(MslBatch* batch,
    const MslMatchConfig configs[], const MslInput inputs[], const uint8_t step_mask[],
    MslObservation observations[], MslTerminal terminals[], uint8_t resetting[]);
MSL_API MslResult msl_batch_truncate(MslBatch* batch, const uint8_t mask[]);
MSL_API MslResult msl_batch_observe(const MslBatch* batch, MslObservation observations[],
                                    MslTerminal terminals[]);

MSL_API MslResult msl_batch_copy(MslBatch* destination, const MslBatch* source,
                                 const uint32_t destination_indices[],
                                 const uint32_t source_indices[], uint32_t count);
// In-place checkpoint and rollback of one environment. Use the exact buffer size returned by
// msl_batch_checkpoint_size. Treat the buffer as opaque. Reset, restore and copy into the
// environment invalidate its checkpoints.
// `pages` lists the aligned uint32 indices of MSL_CHECKPOINT_PAGE_SIZE-byte arena pages to copy.
// NULL with a count of zero selects the whole arena. Rollback can use only captured pages.
// msl_batch_diff_pages takes a full checkpoint and writes one difference flag per arena page,
// up to flag_count. Keep the checkpoint buffer separate from the page and flag arrays.
MSL_API MslResult msl_batch_checkpoint_size(const MslBatch* batch, uint32_t env_index,
                                            size_t* required_size);
MSL_API MslResult msl_batch_checkpoint(const MslBatch* batch, uint32_t env_index, void* buffer,
                                       size_t buffer_size, const uint32_t pages[],
                                       uint32_t page_count);
MSL_API MslResult msl_batch_rollback(MslBatch* batch, uint32_t env_index, const void* buffer,
                                     size_t buffer_size, const uint32_t pages[],
                                     uint32_t page_count);
MSL_API MslResult msl_batch_diff_pages(const MslBatch* batch, uint32_t env_index,
                                       const void* buffer, size_t buffer_size,
                                       uint8_t page_flags[], uint32_t flag_count);
MSL_API MslResult msl_batch_save_size(const MslBatch* batch, uint32_t env_index,
                                      size_t* required_size);
MSL_API MslResult msl_batch_save(const MslBatch* batch, uint32_t env_index, void* buffer,
                                 size_t buffer_size, size_t* written);
MSL_API MslResult msl_batch_restore(MslBatch* batch, uint32_t env_index, const void* buffer,
                                    size_t buffer_size);

#ifdef __cplusplus
}
#endif

#endif
