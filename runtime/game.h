/* What differs between the supported games: names, screen layout and addresses in the program.
 * build.py defines ULTRA_PINBALL for 3-D Ultra Pinball, the predecessor of Creep Night, and
 * LOST_CONTINENT for the third part, which shares most of its code with Creep Night. */
#pragma once
#ifdef ULTRA_PINBALL
/* ================================================================ 3-D Ultra Pinball */
#define GAME_TITLE "3-D Ultra Pinball"
#define GAME_EXE "PINBALL.EXE"
#define GAME_USER_DIR "UltraPinball"

#define TABLE_H 440              /* lines of the table without the status panel */
#define PANEL_Y 442
#define PANEL_H 38

#define A_CONTROLS 0x480f0cu     /* list of everything that can be clicked */
#define A_DEADLINE 0x481930u   /* time of the last step */
#define A_BALLS 0x46ce7cu      /* velocity +0, position +6 (3 x i16) */
#define NBALL 5
#define BALL_SIZE 0xb8u
#define B_TIME 0x1cu           /* used part of the step in percent */
#define B_WAY 0x32u            /* way in the rest of the step (3 x i16) */
#define B_COUNTERS 0x94u       /* three counters, once per step; the third one means caught */
#define B_ON 0xa0u
#define A_NLAYERS 0x46caccu    /* layers that can cover a ball, flags at +0x10 */
#define A_LAYERS 0x46d214u
#define LAYER_SIZE 0x28u
#define A_PAGE 0x470980u       /* finished image, clean background */
#define A_BACK 0x470984u
#define A_LIST 0x469fe8u       /* sprite lists: current, previous, their lengths (i16) */
#define A_LIST_OLD 0x469fecu
#define A_COUNT_OLD 0x469ff4u
#define A_COUNT 0x469ff6u
#define ENTRY 40u
#define E_BALL 0x20u           /* offsets in an entry of the list */
#define E_X 0u
#define E_Y 4u
#define E_W 8u
#define E_H 0xcu
#define E_BITMAP 0x14u
#define E_ANIM 0x1cu
#define E_INDEX 0x18u
#define E_SIZE 0x1cu           /* image number of a ball */
#define E_USED 0x18u           /* 0: not an animation */
#define E_FLAGS 0x24u
#define FL_SHADOW 0            /* balls have none */
#define FL_PLACED 0            /* every sprite is at its own place */
#define FL_SKIP 3              /* tied to a ball or copied into the background */
#define F_DRAW_BALLS 0x42d0b5u
#define F_DRAW_LIST 0x42d687u
#define F_SET_PAGE 0x44ca50u
#define F_SET_CLIP 0x44b0ecu
#define F_GET_BITMAP 0x43f6f8u
#define F_DRAW_BITMAP 0x44aab8u
#define F_DRAW_SPRITE 0x43e534u
#define F_SAVE_SCORES 0x426b2cu
#define F_PHYSICS 0x4280e9u    /* cut out of the main loop by the recompiler */
#define F_SOUND 0x436951u
#define A_BALL 0x46206cu       /* ball that is being calculated */
#define A_CLIP 0x481990u       /* clipping of the current page */
#define A_PAGES 0x4a21d0u
#define A_PAUSED 0x46f1e8u
#define A_STATE 0x46f184u      /* what the main loop has to show instead of the table */
#define A_STEP 0x462050u       /* counts the steps */
#define A_VIEW 0x47157cu       /* camera: matrix +4 (i16, 14 bit), translation +0x4c */
#define A_VIEW_SHIFT 0x471628u /* scale (shift), centre x, y (i16) */
#define A_FLIPPERS 0x470268u   /* first layer +4, previous state +8, state +12 (0..2) */
#define FLIPPER_SIZE 0x78u
#define FLIPPER_HELD 0x60u     /* steps since it was raised */
#define MAX_FLIPPERS 6
#define A_NFLIPPERS 0x46f190u
#define A_FLIPPER_ANIM 0x46f1b8u
#define A_FLIPPER_KEYS 0x46f1d4u /* virtual keys: left, right */
#define A_PLUNGER_KEY 0x46f1ccu
#define A_NUDGE_KEY 0x46f1d0u
#elif defined LOST_CONTINENT
/* ================================================================ 3-D Ultra Pinball: The Lost Continent */
#define GAME_TITLE "The Lost Continent"
#define GAME_EXE "PINBALL3.EXE"
#define GAME_USER_DIR "LostContinent"

#define TABLE_H 416   /* below are only scores and messages, drawn on the table */
#define PANEL_Y 416
#define PANEL_H 64
#define VIEW_TOP 16   /* lines above can be cut off on a wide screen, and from VIEW_BOTTOM: only four flippers reach that far down */
#define VIEW_BOTTOM (M32(A_NFLIPPERS) == 4 ? 416 : 376)
#define A_STATUS 0x440670u     /* places of the texts (x, y, w, h): all, balls, message, 4 others, scores of 4 players */
#define A_NPLAYERS 0x449d18u
#define A_MESSAGE 0x44dba8u    /* 1 and 3: a message instead of balls and scores */

#define A_CONTROLS 0x45cbb4u     /* list of everything that can be clicked */
#define A_DEADLINE 0x444aa0u   /* time of the last step */
#define A_BALLS 0x4458b8u      /* 7 balls of 0xc0 bytes: velocity +0, position +6 (3 x i16) */
#define NBALL 7
#define BALL_SIZE 0xc0u
#define B_TIME 0x18u           /* used part of the step in percent */
#define B_WAY 0x2eu            /* way in the rest of the step (3 x i16) */
#define B_COUNTERS 0x78u       /* three counters, once per step */
#define B_ON 0x84u
#define A_NLAYERS 0x4458acu    /* layers that can cover a ball, flags at +0x10 */
#define A_LAYERS 0x445df8u
#define LAYER_SIZE 0x50u
#define A_PAGE 0x449c80u       /* finished image, clean background */
#define A_BACK 0x449c84u
#define A_LIST 0x44e0e4u       /* sprite lists: current, previous, their lengths (i16) */
#define A_LIST_OLD 0x44e0e8u
#define A_COUNT_OLD 0x44e0ecu
#define A_COUNT 0x44e0eeu
#define ENTRY 40u
#define E_BALL 0x10u              /* offsets in an entry of the list */
#define E_X 0u
#define E_Y 4u
#define E_W 8u
#define E_H 0xcu
#define E_BITMAP 0x18u
#define E_ANIM 0x1cu
#define E_INDEX 0x20u
#define E_SIZE 0x20u           /* image number of a ball */
#define E_USED 0x1cu           /* 0: not an animation */
#define E_FLAGS 0x24u
#define E_DEPTH 0x14u          /* distance of a ball (i16), 0: in front of everything */
#define A_DEPTH 0x4426d4u      /* distance of every pixel of the table (i16), from the ZBX file */
#define FL_SHADOW 0x80
#define FL_PLACED 0x40           /* drawn at x, y, otherwise at its own place */
#define FL_SKIP 0x92
#define F_DRAW_BALLS 0x4075edu
#define F_DRAW_LIST 0x416845u
#define F_SET_PAGE 0x42bb20u
#define F_SET_CLIP 0x42a520u
#define F_GET_BITMAP 0x41f4c8u
#define F_DRAW_BITMAP 0x429f0cu
#define F_DRAW_SPRITE 0x401246u
#define F_SAVE_SCORES 0x409859u
#define F_PHYSICS 0x416d74u
#define F_SOUND 0x40e375u
#define A_BALL 0x4458b4u       /* ball that is being calculated */
#define A_CLIP 0x45d750u       /* clipping of the current page */
#define A_PAGES 0x47df90u
#define A_MAGNET 0x43e88cu     /* layer of the active magnet or -1 */
#define A_TABLE 0x43e2ecu
#define A_PRESSED 0x449d04u    /* flipper keys (or Auto Play) at the last step: left, right */
#define A_PAUSED 0x449cc4u
#define A_FROZEN 0x449cd4u     /* flippers stay where they are */
#define A_STEP 0x43e2fcu       /* counts the steps */
#define A_CAMERA 0x43e9b4u     /* position +8, matrix +0x20 (i16, 14 bit), focal length +0x34, centre x, y */
#define A_FLIPPERS 0x44ab20u   /* first layer +4, previous state +8, state +12 (0..2) */
#define FLIPPER_SIZE 0x84u
#define FLIPPER_HELD 0x70u     /* steps since it was raised */
#define MAX_FLIPPERS 8
#define A_NFLIPPERS 0x449c90u
#define A_FLIPPER_ANIM 0x449cb0u
#define A_FLIPPER_KEYS 0x449e68u /* virtual keys: left, right */
#define A_BALL_STATE 0x4458a0u /* variables in front of the balls that drawing changes */
#define A_NO_FLIPPERS 0x449c98u, 0x449cc8u, 0x449cd8u /* conditions that switch them off */
#define A_HIDDEN_FLIPPER 0x449d28u
#define FLIPPER_RAISED M32(0x440654u) /* function of the table */
#define INI_FILE "PINBALL3.INI"
#define INI_SECTION "PINBALL3"

#elif defined NASCAR || defined THRILLRIDE
/* ================================================================ NASCAR Pinball and Thrillride: a newer engine (tb.c) */
#define TB_ENGINE
#define SCR_W 800
#define SCR_H 600
#define GAME_EXE "PINBALL.EXE"
#ifdef NASCAR
#define TABLE_H 520              /* lines of the table without the status bar */
#define VIEW_TOP 28               /* balls and flippers stay between these lines, the others can be cut off */
#define VIEW_BOTTOM (M32(0x453ba4) == 4200 ? 500 : 478) /* the flippers of the speedway are lower */
#define FLIPPERS_END 437
#define PANEL_Y 520
#define PANEL_H 80
#define GAME_TITLE "NASCAR Pinball"
#define GAME_USER_DIR "NascarPinball"
#define CD_LABEL "NASCARPB"
#define REG_SETTINGS "Software\\Sierra On-Line\\3D Ultra NASCAR Pinball\\Settings"
#define GAME_IS_NASCAR 1
#define A_CONTROLS 0x454ebcu
#define A_KEY_WANTED 0x451abcu
#define A_NAME_ID 0x2b0du      /* text fields for the names of the players: control, key routine, text */
#define F_FIELD_KEY 0x407b20u
#define FIELD_ARGS 2
#define F_TEXT 0x70u
#define A_SHIFT_STATE 0x454f34u
#define P_WINDOW 0x50
#else
#define TABLE_H 549              /* the field on the left of the bar is higher and covers the table */
#define VIEW_TOP 55              /* lines above can be cut off on a wide screen */
#define VIEW_BOTTOM TABLE_H
#define FIELD_W 177
#define FIELD_Y 499
#define A_SCREEN 0x489428u       /* finished image, the same without anything that moves: pixels at +0xc (555) */
#define A_EMPTY 0x489424u
#define PANEL_Y 500
#define PANEL_H 100
#define GAME_TITLE "Thrillride"
#define GAME_USER_DIR "Thrillride"
#define CD_LABEL "THRILLRIDE"
#define REG_SETTINGS "Software\\Sierra On-Line\\3D Ultra Pinball ThrillRide\\Settings"
#define GAME_IS_NASCAR 0
#define A_CONTROLS 0x48aa64u
#define A_KEY_WANTED 0x478360u
#define A_NAME_ID 0x2b0bu
#define F_FIELD_KEY 0x43d420u
#define FIELD_ARGS 3
#define F_TEXT 0xb0u
#define P_WINDOW 0x60
#endif
#define INI_FILE "PINBALL.INI"
#define INI_SECTION "PINBALL"
#else
/* ================================================================ Creep Night */
#define GAME_TITLE "Creep Night"
#define GAME_EXE "PINBALL2.EXE"
#define GAME_USER_DIR "CreepNight"

#define TABLE_H 414              /* lines of the table without the edge of the status panel */
#define PANEL_Y 416
#define PANEL_H 64

#define A_CONTROLS 0x4867dcu     /* list of everything that can be clicked */
#define A_DEADLINE 0x4668fcu   /* time of the last step */
#define A_BALLS 0x4686b8u      /* 7 balls of 0xbc bytes: velocity +0, position +6 (3 x i16) */
#define NBALL 7
#define BALL_SIZE 0xbcu
#define B_TIME 0x18u           /* used part of the step in percent */
#define B_WAY 0x2eu            /* way in the rest of the step (3 x i16) */
#define B_COUNTERS 0x78u       /* three counters, once per step */
#define B_ON 0x84u
#define A_NLAYERS 0x4686acu    /* layers that can cover a ball, flags at +0x10 */
#define A_LAYERS 0x468bdcu
#define LAYER_SIZE 0x4cu
#define A_PAGE 0x46c744u       /* finished image, clean background */
#define A_BACK 0x46c748u
#define A_LIST 0x475778u       /* sprite lists: current, previous, their lengths (i16) */
#define A_LIST_OLD 0x47577cu
#define A_COUNT_OLD 0x475780u
#define A_COUNT 0x475782u
#define ENTRY 36u
#define E_BALL 0u              /* offsets in an entry of the list */
#define E_X 4u
#define E_Y 8u
#define E_W 0xcu
#define E_H 0x10u
#define E_BITMAP 0x14u
#define E_ANIM 0x18u
#define E_INDEX 0x1cu
#define E_SIZE 0x1cu           /* image number of a ball */
#define E_USED 0x18u           /* 0: not an animation */
#define E_FLAGS 0x20u
#define FL_SHADOW 0x80
#define FL_PLACED 0x40           /* drawn at x, y, otherwise at its own place */
#define FL_SKIP 0x92
#define F_DRAW_BALLS 0x404f3bu
#define F_DRAW_LIST 0x414197u
#define F_SET_PAGE 0x44b167u
#define F_SET_CLIP 0x449538u
#define F_GET_BITMAP 0x43cf20u
#define F_DRAW_BITMAP 0x448f26u
#define F_DRAW_SPRITE 0x43b992u
#define F_SAVE_SCORES 0x40744fu
#define F_PHYSICS 0x41471cu
#define F_SOUND 0x40c1b0u
#define A_BALL 0x4686b4u       /* ball that is being calculated */
#define A_CLIP 0x487378u       /* clipping of the current page */
#define A_PAGES 0x4a7bb8u
#define A_MAGNET 0x45d710u     /* layer of the active magnet or -1 */
#define A_TABLE 0x45d294u
#define A_PRESSED 0x46c7c8u    /* flipper keys (or Auto Play) at the last step: left, right */
#define A_PAUSED 0x46c788u
#define A_FROZEN 0x46c798u     /* flippers stay where they are */
#define A_STEP 0x45d2a4u       /* counts the steps */
#define A_VIEW 0x47619cu       /* camera: matrix +4 (i16, 14 bit), translation +0x4c */
#define A_VIEW_SHIFT 0x476248u /* scale (shift), centre x, y (i16) */
#define A_FLIPPERS 0x46d584u   /* first layer +4, previous state +8, state +12 (0..2) */
#define FLIPPER_SIZE 0x84u
#define FLIPPER_HELD 0x70u     /* steps since it was raised */
#define MAX_FLIPPERS 8
#define A_NFLIPPERS 0x46c754u
#define A_FLIPPER_ANIM 0x46c774u
#define A_FLIPPER_KEYS 0x46c8d8u /* virtual keys: left, right */
#define A_BALL_STATE 0x4686a0u /* variables in front of the balls that drawing changes */
#define A_NO_FLIPPERS 0x46c75cu, 0x46c78cu, 0x46c79cu /* conditions that switch them off */
#define A_HIDDEN_FLIPPER 0x46c7ecu
#define FLIPPER_RAISED M32(0x4617f4u + M32(A_TABLE) * 0x4c) /* function of the table */
#define INI_FILE "PINBALL2.INI"
#define INI_SECTION "PINBALL2"
#endif
#ifndef SCR_W
#define SCR_W 640
#define SCR_H 480
#endif
#if !defined ULTRA_PINBALL && !defined LOST_CONTINENT && !defined TB_ENGINE
#define CREEP_NIGHT
#endif
