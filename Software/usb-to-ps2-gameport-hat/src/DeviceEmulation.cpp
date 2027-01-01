#include "DeviceEmulation.h"

#include "Config.h"
#include "KeyboardAction.h"

#define CLAMP(value, min, max) ((value) < (min) ? (min) : ((value) > (max) ? (max) : (value)))

#define JOY_AXIS_TO_MOUSE_DELTA(axis, speed)                                              \
  (((axis) < JOY_AXIS_CENTER) ? -(((uint16_t)(JOY_AXIS_CENTER - (axis)) << (speed)) >> 6) \
                              : +(((uint16_t)((axis)-JOY_AXIS_CENTER) << (speed)) >> 6))

#define MOUSE_DELTA_TO_JOY_AXIS(delta, speed) \
  (CLAMP(JOY_AXIS_CENTER + (((delta) << (speed)) >> 1), 0, 0xFF))

static KeyBuffer tmp_key_buffer;

// keys which are currently held down (one bit for each entry of the KB_EMU mappings)
static uint32_t held_axis_keys = 0;
static uint32_t held_btn_keys = 0;

static void update_held_keys(uint32_t* const held_keys, uint8_t key_idx, bool key_down);
static bool is_held(uint32_t held_keys, uint8_t mapping_idx);
static int8_t get_held_direction(uint8_t mapping_idx, bool key_down);

static void sync_kb_emu_keys(VirtualKeyboard* const keyboard, KeyboardCodes code, bool key_down);

void joy_emulate_keyboard(VirtualKeyboard* const keyboard,
                          JoystickState const* const old_state,
                          JoystickState const* const new_state) {
  bool key_down;

  // Axes
  for (uint8_t axis_idx = 0; axis_idx < JoystickState::NUM_AXES; axis_idx++) {
    for (int8_t positive = 0; positive < 2; positive++) {
      key_down = JOY_AXIS_TEST(new_state->axes[axis_idx], positive);
      if (key_down != JOY_AXIS_TEST(old_state->axes[axis_idx], positive)) {
        sync_kb_emu_keys(keyboard, KB_EMU_AXIS_MAPPINGS[(axis_idx << 1) + positive][0], key_down);
      }
    }
  }

  // Buttons
  for (uint8_t button = 0; button < JoystickState::NUM_BUTTONS; button++) {
    key_down = new_state->buttons[button] > 0;
    if (key_down != (old_state->buttons[button] > 0)) {
      sync_kb_emu_keys(keyboard, KB_EMU_BTN_MAPPINGS[button][0], key_down);
    }
  }
}

void joy_emulate_mouse(VirtualMouse* const mouse,
                       JoystickState const* const new_state,
                       uint8_t mouse_emu_speed) {
  int16_t d_x;
  int16_t d_y;
  uint8_t button_state;
  MouseState new_mouse_state = mouse->pop_state();
  if (!new_mouse_state.changed) {
    new_mouse_state.d_x = 0;
    new_mouse_state.d_y = 0;
    new_mouse_state.d_wheel = 0;
  }

  // X- & Y-Axis 1
  d_x = JOY_AXIS_TO_MOUSE_DELTA(new_state->axes[0], mouse_emu_speed);
  d_y = JOY_AXIS_TO_MOUSE_DELTA(new_state->axes[1], mouse_emu_speed);
  if (d_x != 0 || d_y != 0) {
    new_mouse_state.d_x = d_x;
    new_mouse_state.d_y = d_y;
    new_mouse_state.changed = true;
  }

  // Y-Axis 2
  if (JOY_AXIS_TEST(new_state->axes[3], false)) {
    new_mouse_state.d_wheel = CLAMP(mouse_emu_speed >> 1, 1, 7);;
    new_mouse_state.changed = true;
  } else if (JOY_AXIS_TEST(new_state->axes[3], true)) {
    new_mouse_state.d_wheel = -CLAMP(mouse_emu_speed >> 1, 1, 7);;
    new_mouse_state.changed = true;
  }

  // Buttons
  if (new_state->changed) {
    for (uint8_t button = 0; button < MouseState::NUM_BUTTONS; button++) {
      button_state = new_state->buttons[button];
      if (button_state != new_mouse_state.buttons[button]) {
        new_mouse_state.buttons[button] = button_state;
        new_mouse_state.changed = true;
      }
    }
  }

  // push back updated state
  mouse->update_state(&new_mouse_state);
}

void keyboard_emulate_joy(VirtualJoystick* const joystick, VirtualKeyboard* const keyboard) {
  JoystickState new_joy_state = joystick->pop_state();

  // prepare temporary key buffer
  tmp_key_buffer.clear();

  // for each keyboard action
  while (true) {
    KeyboardAction kb_action = keyboard->deq();
    if (kb_action.type == KbActionNone) {
      break;
    }
    // don't consume key
    tmp_key_buffer.enq(kb_action);

    //
    // Axis handling
    //
    uint8_t axis_mapping_idx;
    for (axis_mapping_idx = 0; axis_mapping_idx < (NUM_KB_EMU_AXIS_MAPPINGS << 1);
         axis_mapping_idx++) {
      if (kb_action.code == KB_EMU_AXIS_MAPPINGS[axis_mapping_idx >> 1][axis_mapping_idx % 2]) {
        break;
      }
    }
    update_held_keys(&held_axis_keys, axis_mapping_idx, kb_action.type == KbActionMake);
    axis_mapping_idx >>= 1;

    if (axis_mapping_idx < NUM_KB_EMU_AXIS_MAPPINGS) {
      uint8_t axis = JOY_AXIS_CENTER;
      int8_t direction = get_held_direction(axis_mapping_idx, kb_action.type == KbActionMake);
      if (direction != 0) {
        JOY_AXIS_SET(axis, direction > 0);
      }
      if (new_joy_state.axes[axis_mapping_idx >> 1] != axis) {
        new_joy_state.axes[axis_mapping_idx >> 1] = axis;
        new_joy_state.changed = true;
      }
    }

    //
    // Button handling
    //
    uint8_t btn_mapping_idx;
    for (btn_mapping_idx = 0; btn_mapping_idx < (NUM_KB_EMU_BTN_MAPPINGS << 1); btn_mapping_idx++) {
      if (kb_action.code == KB_EMU_BTN_MAPPINGS[btn_mapping_idx >> 1][btn_mapping_idx % 2]) {
        break;
      }
    }
    update_held_keys(&held_btn_keys, btn_mapping_idx, kb_action.type == KbActionMake);
    btn_mapping_idx >>= 1;

    if ((axis_mapping_idx >= NUM_KB_EMU_AXIS_MAPPINGS) &&
        (btn_mapping_idx < NUM_KB_EMU_BTN_MAPPINGS)) {
      // MAKE
      if (kb_action.type == KbActionMake) {
        if (new_joy_state.buttons[btn_mapping_idx] < 1) {
          new_joy_state.buttons[btn_mapping_idx] = 1;
          new_joy_state.changed = true;
        }
      }
      // BREAK
      else {
        if ((new_joy_state.buttons[btn_mapping_idx] != 0) &&
            !is_held(held_btn_keys, btn_mapping_idx)) {
          new_joy_state.buttons[btn_mapping_idx] = 0;
          new_joy_state.changed = true;
        }
      }
    }
  }

  // restore actions we did not consume
  while (tmp_key_buffer.length() > 0) {
    keyboard->enq(tmp_key_buffer.deq());
  }

  // push back updated state
  joystick->update_state(&new_joy_state, true, false);
}

void keyboard_emulate_mouse(VirtualMouse* const mouse,
                            VirtualKeyboard* const keyboard,
                            uint8_t mouse_emu_speed) {
  MouseState new_mouse_state = mouse->pop_state();

  // prepare temporary key buffer
  tmp_key_buffer.clear();

  // for each keyboard action
  while (true) {
    KeyboardAction kb_action = keyboard->deq();
    if (kb_action.type == KbActionNone) {
      break;
    }
    // don't consume key
    tmp_key_buffer.enq(kb_action);

    //
    // Axis handling
    //
    uint8_t axis_mapping_idx;
    for (axis_mapping_idx = 0; axis_mapping_idx < (NUM_KB_EMU_AXIS_MAPPINGS << 1);
         axis_mapping_idx++) {
      if (kb_action.code == KB_EMU_AXIS_MAPPINGS[axis_mapping_idx >> 1][axis_mapping_idx % 2]) {
        break;
      }
    }
    update_held_keys(&held_axis_keys, axis_mapping_idx, kb_action.type == KbActionMake);
    axis_mapping_idx >>= 1;

    if (axis_mapping_idx < 8) {
      int8_t direction = get_held_direction(axis_mapping_idx, kb_action.type == KbActionMake);
      switch (axis_mapping_idx >> 1) {
        case 0:  // Left / Right
          new_mouse_state.d_x = direction * (1 << mouse_emu_speed);
          new_mouse_state.changed = true;
          break;
        case 1:  // Up / Down
          new_mouse_state.d_y = direction * (1 << mouse_emu_speed);
          new_mouse_state.changed = true;
          break;
        case 3:  // Scroll Up / Scroll Down
          new_mouse_state.d_wheel = -direction * CLAMP(mouse_emu_speed >> 1, 1, 7);
          new_mouse_state.changed = true;
          break;
      }
    }

    //
    // Button handling
    //
    uint8_t btn_mapping_idx;
    for (btn_mapping_idx = 0; btn_mapping_idx < (NUM_KB_EMU_BTN_MAPPINGS << 1); btn_mapping_idx++) {
      if (kb_action.code == KB_EMU_BTN_MAPPINGS[btn_mapping_idx >> 1][btn_mapping_idx % 2]) {
        break;
      }
    }
    update_held_keys(&held_btn_keys, btn_mapping_idx, kb_action.type == KbActionMake);
    btn_mapping_idx >>= 1;

    if ((axis_mapping_idx >= NUM_KB_EMU_AXIS_MAPPINGS) &&
        (btn_mapping_idx < MouseState::NUM_BUTTONS)) {
      // MAKE
      if (kb_action.type == KbActionMake) {
        if (new_mouse_state.buttons[btn_mapping_idx] < 1) {
          new_mouse_state.buttons[btn_mapping_idx] = 1;
          new_mouse_state.changed = true;
        }
      }
      // BREAK
      else {
        if ((new_mouse_state.buttons[btn_mapping_idx] != 0) &&
            !is_held(held_btn_keys, btn_mapping_idx)) {
          new_mouse_state.buttons[btn_mapping_idx] = 0;
          new_mouse_state.changed = true;
        }
      }
    }
  }

  // restore actions we did not consume
  while (tmp_key_buffer.length() > 0) {
    keyboard->enq(tmp_key_buffer.deq());
  }

  // keep velocity
  if ((new_mouse_state.d_x != 0) || (new_mouse_state.d_y != 0) || (new_mouse_state.d_wheel != 0)) {
    new_mouse_state.changed = true;
  }

  // push back updated state
  mouse->update_state(&new_mouse_state);
}

void release_emulated_inputs(VirtualKeyboard* const keyboard,
                             VirtualMouse* const mouse,
                             VirtualJoystick* const joystick,
                             JoystickState const* const keyboard_emu_state) {
  held_axis_keys = 0;
  held_btn_keys = 0;

  // changed, but nothing is pressed
  JoystickState joy_state;
  if (keyboard_emu_state != NULL) {
    joy_emulate_keyboard(keyboard, keyboard_emu_state, &joy_state);
  }
  joy_state.changed = true;
  joystick->update_state(&joy_state, true, false);

  MouseState mouse_state;
  mouse_state.changed = true;
  mouse->update_state(&mouse_state);
}

void mouse_emulate_joy(VirtualJoystick* const joystick,
                       MouseState const* const new_state,
                       uint8_t mouse_emu_speed) {
  uint8_t axis;
  uint8_t button_state;
  JoystickState new_joy_state = joystick->pop_state();

  // X-Axis 1
  axis = MOUSE_DELTA_TO_JOY_AXIS(new_state->changed ? new_state->d_x : 0, mouse_emu_speed);
  if ((axis != JOY_AXIS_CENTER) && (axis != new_joy_state.axes[0])) {
    new_joy_state.axes[0] = axis;
    new_joy_state.changed = true;
  }

  // Y-Axis 1
  axis = MOUSE_DELTA_TO_JOY_AXIS(new_state->changed ? new_state->d_y : 0, mouse_emu_speed);
  if ((axis != JOY_AXIS_CENTER) && (axis != new_joy_state.axes[1])) {
    new_joy_state.axes[1] = axis;
    new_joy_state.changed = true;
  }

  // Y-Axis 2
  axis = MOUSE_DELTA_TO_JOY_AXIS(new_state->changed ? new_state->d_wheel : 0, mouse_emu_speed);
  axis = combine_axes(new_joy_state.axes[3], axis);
  if (axis != new_joy_state.axes[3]) {
    new_joy_state.axes[3] = axis;
    new_joy_state.changed = true;
  }

  // Buttons
  if (new_state->changed) {
    for (uint8_t button = 0; button < MouseState::NUM_BUTTONS; button++) {
      button_state = new_state->buttons[button];
      if (button_state != new_joy_state.buttons[button]) {
        new_joy_state.buttons[button] = button_state;
        new_joy_state.changed = true;
      }
    }
  }

  // push back updated state
  joystick->update_state(&new_joy_state, true, false);
}

static void sync_kb_emu_keys(VirtualKeyboard* const keyboard, KeyboardCodes code, bool key_down) {
  if (code == NoKey) {
    return;
  }

  KeyboardAction kb_action;
  kb_action.type = key_down ? KbActionMake : KbActionBreak;
  kb_action.code = code;
  keyboard->enq(kb_action);
}

static void update_held_keys(uint32_t* const held_keys, uint8_t key_idx, bool key_down) {
  // key is not mapped
  if (key_idx >= (NUM_KB_EMU_AXIS_MAPPINGS << 1)) {
    return;
  }
  if (key_down) {
    *held_keys |= (1UL << key_idx);
  } else {
    *held_keys &= ~(1UL << key_idx);
  }
}

static bool is_held(uint32_t held_keys, uint8_t mapping_idx) {
  return ((held_keys >> (mapping_idx << 1)) & 0x3) != 0;
}

/**
 * Returns -1, 0 or +1 for an axis after one of its keys changed.
 * The last pressed key wins, releasing it returns to the opposite key if that is still held.
 */
static int8_t get_held_direction(uint8_t mapping_idx, bool key_down) {
  int8_t direction = (mapping_idx % 2) ? 1 : -1;
  bool same_held = is_held(held_axis_keys, mapping_idx);
  bool opposite_held = is_held(held_axis_keys, mapping_idx ^ 1);

  if (key_down) return direction;
  if (opposite_held) return -direction;
  return same_held ? direction : 0;
}
