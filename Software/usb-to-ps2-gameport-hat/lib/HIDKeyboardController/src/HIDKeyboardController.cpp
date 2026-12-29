#include "HIDKeyboardController.h"

static const KeyboardCodes keycode_table[] = {
    NoKey,
    OverrunError,
    POSTFail,
    NoKey,
    aA,
    bB,
    cC,
    dD,
    eE,
    fF,
    gG,
    hH,
    iI,
    jJ,
    kK,
    lL,
    mM,
    nN,
    oO,
    pP,
    qQ,
    rR,
    sS,
    tT,
    uU,
    vV,
    wW,
    xX,
    yY,
    zZ,
    Key1Exclamation,
    Key2At,
    Key3Hash,
    Key4Dollar,
    Key5Percent,
    Key6Caret,
    Key7Ampersand,
    Key8Asterisk,
    Key9LeftParen,
    Key0RightParen,
    Return,
    Escape,
    Backspace,
    Tab,
    Space,
    MinusUnderscore,
    EqualPlus,
    BracketLeftCurlyLeft,
    BracketRightCurlyRight,
    BackslashPipe,
    Europe1,
    SemicolonColon,
    QuoteDoubleQuote,
    BacktickTilde,
    CommaLess,
    PeriodGreater,
    SlashQuestion,
    CapsLock,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12,
    PrintScreen,
    ScrollLock,
    Pause,  // Break if CTRL is presseed
    Insert,
    Home,
    PageUp,
    Delete,
    End,
    PageDown,
    RightArrow,
    LeftArrow,
    DownArrow,
    UpArrow,
    NumLock,
    KeypadDiv,
    KeypadMul,
    KeypadMinus,
    KeypadPlus,
    KeypadEnter,
    Keypad1End,
    Keypad2Down,
    Keypad3PageDn,
    Keypad4Left,
    Keypad5,
    Keypad6Right,
    Keypad7Home,
    Keypad8Up,
    Keypad9PageUp,
    Keypad0Insert,
    KeypadDotDelete,
    Europe2,
    App,
    NoKey,
    KeypadEqual,
    F13,
    F14,
    F15,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    Keypad,
    NoKey,
    KeyboardIntL1,
    KeyboardIntL2,
    KeyboardIntL3,
    KeyboardIntL4,
    KeyboardIntL5,
    KeyboardIntL6,
    NoKey,
    NoKey,
    NoKey,
    KeyboardLang1,
    KeyboardLang2,
    KeyboardLang3,
    KeyboardLang4,
    KeyboardLang5,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    NoKey,
    LeftControl,
    LeftShift,
    LeftAlt,
    LeftGUI,
    RightControl,
    RightShift,
    RightAlt,
    RightGUI,
};

extern "C" {
void __usb_kbd_dummy_callback(uint8_t const *const data, uint8_t length) {}
}
/**
 * implement in your code if you want to capture packages.
 */
void usb_data_received(uint8_t const *const data, uint8_t length)
    __attribute__((weak, alias("__usb_kbd_dummy_callback")));

void usb_data_sent(uint8_t const *const data, uint8_t length)
    __attribute__((weak, alias("__usb_kbd_dummy_callback")));

HIDKeyboardController::HIDKeyboardController(HID *driver) : driver(driver) {
  driver->SetReportParser(0, this);
  modifier_state = ModNone;
  led_state = KbLedNone;
  memset(prev_state, NoKey, KEYBOARD_KRO);
}

bool HIDKeyboardController::is_connected() { return driver->isReady(); }

KeyboardModifierState HIDKeyboardController::get_modifier_state() { return modifier_state; };

void HIDKeyboardController::release_all_keys() {
  // new keyboards start with LEDs turned off
  led_state = KbLedNone;

  bool pressed = modifier_state != ModNone;
  for (uint8_t i = 0; i < KEYBOARD_KRO; i++) {
    pressed |= (prev_state[i] != 0) && (prev_state[i] != NoKey);
  }
  if (pressed) {
    uint8_t empty_report[2 + KEYBOARD_KRO] = {0};
    HIDKeyboardController::Parse(NULL, 0, sizeof(empty_report), empty_report);
  }
}

KeyboardAction HIDKeyboardController::deq() {
  KeyboardAction kb_action;

  // keys are not released by the device if it is unplugged
  if (!driver->isReady()) {
    release_all_keys();
  }

  if (key_buffer.length() > 0) {
    kb_action = key_buffer.deq();
  } else {
    kb_action.type = KbActionNone;
  }
  return kb_action;
}

void HIDKeyboardController::set_led_state(KeyboardLeds new_state) {
  if (!is_connected() || new_state == led_state) {
    return;
  }
  led_state = new_state;

  send_report_buffer[0] = 0;
  if (led_state & KbLedNumLock) send_report_buffer[0] |= 0x1;
  if (led_state & KbLedCapsLock) send_report_buffer[0] |= 0x2;
  if (led_state & KbLedScrollLock) send_report_buffer[0] |= 0x4;

  driver->SetReport(0, 0, 2, 0, 1, send_report_buffer);
  usb_data_sent(send_report_buffer, 1);
}

void HIDKeyboardController::Parse(HID * /* hid */, uint32_t /* is_rpt_id */, uint32_t len,
                                  uint8_t *buf) {
  KeyboardAction kb_action;

  usb_data_received(buf, (uint8_t)len);

  // handle modifier keys
  if (len > 0) {
    KeyboardModifierState old_modifier_state = modifier_state;
    modifier_state = static_cast<KeyboardModifierState>(buf[0]);

    if ((old_modifier_state & ModLeftCtrl) != (modifier_state & ModLeftCtrl)) {
      kb_action.code = LeftControl;
      kb_action.type = (modifier_state & ModLeftCtrl) ? KbActionMake : KbActionBreak;
      key_buffer.enq(kb_action);
    }
    if ((old_modifier_state & ModLeftShift) != (modifier_state & ModLeftShift)) {
      kb_action.code = LeftShift;
      kb_action.type = (modifier_state & ModLeftShift) ? KbActionMake : KbActionBreak;
      key_buffer.enq(kb_action);
    }
    if ((old_modifier_state & ModLeftAlt) != (modifier_state & ModLeftAlt)) {
      kb_action.code = LeftAlt;
      kb_action.type = (modifier_state & ModLeftAlt) ? KbActionMake : KbActionBreak;
      key_buffer.enq(kb_action);
    }
    if ((old_modifier_state & ModLeftGUI) != (modifier_state & ModLeftGUI)) {
      kb_action.code = LeftGUI;
      kb_action.type = (modifier_state & ModLeftGUI) ? KbActionMake : KbActionBreak;
      key_buffer.enq(kb_action);
    }
    if ((old_modifier_state & ModRightCtrl) != (modifier_state & ModRightCtrl)) {
      kb_action.code = RightControl;
      kb_action.type = (modifier_state & ModRightCtrl) ? KbActionMake : KbActionBreak;
      key_buffer.enq(kb_action);
    }
    if ((old_modifier_state & ModRightShift) != (modifier_state & ModRightShift)) {
      kb_action.code = RightShift;
      kb_action.type = (modifier_state & ModRightShift) ? KbActionMake : KbActionBreak;
      key_buffer.enq(kb_action);
    }
    if ((old_modifier_state & ModRightAlt) != (modifier_state & ModRightAlt)) {
      kb_action.code = RightAlt;
      kb_action.type = (modifier_state & ModRightAlt) ? KbActionMake : KbActionBreak;
      key_buffer.enq(kb_action);
    }
    if ((old_modifier_state & ModRightGUI) != (modifier_state & ModRightGUI)) {
      kb_action.code = RightGUI;
      kb_action.type = (modifier_state & ModRightGUI) ? KbActionMake : KbActionBreak;
      key_buffer.enq(kb_action);
    }
  }

  // Too many keys pressed (ErrorRollOver): the report does not contain the
  // actual keys, so keep the previous state until the next valid report.
  if ((len > 2) && (buf[2] == 0x01)) {
    return;
  }

  // unknown keys
  for (uint32_t i = 2; (i < len) && (i < 2 + KEYBOARD_KRO); i++) {
    if (buf[i] >= sizeof(keycode_table) / sizeof(keycode_table[0])) buf[i] = 0;
  }

  // handle keys
  for (uint32_t i = 0; i < KEYBOARD_KRO; i++) {
    bool down = (len > 2 + i) && (buf[2 + i] > 0);
    bool up = prev_state[i] != NoKey;

    for (uint32_t j = 0; j < KEYBOARD_KRO; j++) {
      if ((len > 2 + i) && (buf[2 + i] == prev_state[j])) down = false;
      if ((len > 2 + j) && (buf[2 + j] == prev_state[i])) up = false;
    }

    if (down) {
      KeyboardCodes key = keycode_table[buf[2 + i]];
      // handle Pause / Break
      if ((key == Pause) && (modifier_state & (ModLeftCtrl | ModRightCtrl))) {
        key = Break;
      }
      // enqueue MAKE
      if (key != NoKey) {
        kb_action.code = key;
        kb_action.type = KbActionMake;
        key_buffer.enq(kb_action);
      }
    }

    if (up) {
      KeyboardCodes key = keycode_table[prev_state[i]];
      // enqueue BREAK
      if (key != NoKey) {
        kb_action.code = key;
        kb_action.type = KbActionBreak;
        key_buffer.enq(kb_action);
      }
    }
  }

  // update prev. state
  for (uint32_t i = 0; i < KEYBOARD_KRO; i++) {
    // ignore overrun
    if (len > 2 + i) {
      prev_state[i] = buf[2 + i];
    } else
      prev_state[i] = NoKey;
  }
};
