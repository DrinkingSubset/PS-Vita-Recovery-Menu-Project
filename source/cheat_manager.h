#pragma once
/*
 * cheat_manager.h - Cheat Manager (rebuilt in v1.2.6)
 *
 * A) Vita games - VitaCheat
 *    Plugin:  vitacheat.skprx in *KERNEL (ur0:tai/), ux0:vitacheat/vitacheat.suprx,
 *             ux0:vitacheat/font/font.dat
 *    Cheats:  ux0:vitacheat/db/TITLEID.psv
 *               _V0 Cheat name   <- off (turn it on in game with L + Right)
 *               _V1 Cheat name   <- on by itself when the game starts
 *               $XXXX XXXXXXXX XXXXXXXX
 *    Source:  github.com/r0ah/vitacheat (db/)
 *
 * B) PSP games in Adrenaline - CWCheat
 *    Plugin:  ux0:pspemu/seplugins/cwcheat/cwcheat.prx, turned on in
 *             ux0:pspemu/seplugins/game.txt ("ms0:/seplugins/cwcheat/cwcheat.prx 1")
 *    Cheats:  ux0:pspemu/seplugins/cwcheat/cheat.db
 *               _S ULUS-10041    <- game ID
 *               _G Game name
 *               _C0 Cheat name   <- off;  _C1 = on when the game starts
 *               _L 0x........ 0x........
 *    Source:  github.com/Saramagrean/CWCheat-Database-Plus-
 *
 * The app cannot run at the same time as a game, so cheats are switched on
 * or off here BEFORE the game starts (the _V1 / _C1 marks). While playing,
 * use the plugin's own menu. On/off changes are written straight to the
 * file (one character), so nothing else in it changes.
 */

void cheat_manager_screen_run(void *font);
