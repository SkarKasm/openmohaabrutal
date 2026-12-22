// Brutally MoHAA for Quest: input hooks the engine's Android changes call.
// GPL-2.0-or-later, like OpenMoHAA.
//
// The plain (flat) build takes input through SDL: a Bluetooth gamepad, keyboard and mouse
// work as on the PC. The VR build will feed the Touch controllers in here from OpenXR.

#include "../../code/qcommon/q_shared.h"

// Called once a frame from Com_Frame, before the event loop.
void IN_Android_Commands(void) {}

// Called from CL_CreateCmd: lets the platform add movement and aim to the command.
void CL_AndroidMove(usercmd_t* cmd, float frame_msec) {
  (void) cmd;
  (void) frame_msec;
}
