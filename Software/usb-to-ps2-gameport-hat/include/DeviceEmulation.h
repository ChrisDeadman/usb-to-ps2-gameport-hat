#ifndef _DEVICE_EMULATION_H_
#define _DEVICE_EMULATION_H_

#include "JoystickState.h"
#include "MouseState.h"
#include "VirtualJoystick.h"
#include "VirtualKeyboard.h"
#include "VirtualMouse.h"

void joy_emulate_keyboard(VirtualKeyboard* const keyboard,
                          JoystickState const* const old_state,
                          JoystickState const* const new_state);

void joy_emulate_mouse(VirtualMouse* const mouse,
                       JoystickState const* const new_state,
                       uint8_t mouse_emu_speed);

void keyboard_emulate_joy(VirtualJoystick* const joystick, VirtualKeyboard* const keyboard);

void keyboard_emulate_mouse(VirtualMouse* const mouse,
                            VirtualKeyboard* const keyboard,
                            uint8_t mouse_emu_speed);

/**
 * Releases everything that is held down by the emulation modes.
 *
 * keyboard_emu_state is the state last passed to joy_emulate_keyboard,
 * or NULL if that mode is not active.
 */
void release_emulated_inputs(VirtualKeyboard* const keyboard,
                             VirtualMouse* const mouse,
                             VirtualJoystick* const joystick,
                             JoystickState const* const keyboard_emu_state);

void mouse_emulate_joy(VirtualJoystick* const joystick,
                       MouseState const* const new_state,
                       uint8_t mouse_emu_speed);

#endif /* _DEVICE_EMULATION_H_ */
