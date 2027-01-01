#include "HIDJoystickController.h"

extern "C" {
void __usb_joy_dummy_callback(uint8_t const *const data, uint8_t length) {}
}
/**
 * implement in your code if you want to capture packages.
 */
void usb_data_received(uint8_t const *const data, uint8_t length)
    __attribute__((weak, alias("__usb_joy_dummy_callback")));

HIDJoystickController::HIDJoystickController(USBHost *usb)
    : HIDUniversal::HIDUniversal(usb), usb(usb), hidParser(usb) {
  SetReportParser(0, this);
}

static bool is_joystick(HIDReportUsageDescription const *const desc) {
  return (desc->applicationPage == 0x01) && (desc->applicationUsage == 0x04);
}

bool HIDJoystickController::is_connected() { return isReady(); }

HIDJoystickControllerState HIDJoystickController::pop_state() {
  HIDJoystickControllerState state_copy = state;
  state.changed = false;
  return state_copy;
}

void HIDJoystickController::Parse(HID * /* hid */, uint32_t /* is_rpt_id */, uint32_t len,
                                  uint8_t *buf) {
  usb_data_received(buf, (uint8_t)len);

  uint8_t axisIdx = 0;
  uint8_t buttonIdx = 0;
  uint8_t hatIdx = 0;

  uint32_t bufIdx = 0;
  uint8_t bitIdx = 0;
  uint8_t reportId = 0;
  bool isKnownReport = false;

  // first byte is the report ID if the device uses them
  if (hidParser.getUsageDescription(0)->reportId != 0) {
    if (len < 1) return;
    reportId = buf[bufIdx++];
  }

  for (uint8_t idx = 0; idx < hidParser.getUsageDescriptionCount(); idx++) {
    HIDReportUsageDescription const *const desc = hidParser.getUsageDescription(idx);
    bool isJoystick = is_joystick(desc) && !desc->placeholder;

    // find out where the values are stored
    uint8_t *output = NULL;
    uint8_t outputSize = 0;
    uint8_t *outputIdx = NULL;
    uint8_t neutralValue = 0;

    // axes
    if (isJoystick && desc->usagePage == 0x01 && desc->usage >= 0x30 && desc->usage <= 0x38) {
      output = &state.axes[axisIdx];
      outputSize = HIDJoystickControllerState::NUM_AXES - axisIdx;
      outputIdx = &axisIdx;
      neutralValue = JOY_AXIS_CENTER;
    }
    // HAT
    else if (isJoystick && desc->usagePage == 0x01 && desc->usage == 0x39) {
      output = &state.hats[hatIdx];
      outputSize = HIDJoystickControllerState::NUM_HATS - hatIdx;
      outputIdx = &hatIdx;
      neutralValue = JOY_HAT_CENTER;
    }
    // buttons
    else if (isJoystick && desc->usagePage == 0x09) {
      output = &state.buttons[buttonIdx];
      outputSize = HIDJoystickControllerState::NUM_BUTTONS - buttonIdx;
      outputIdx = &buttonIdx;
    }

    uint8_t numValues = min(desc->reportCount, outputSize);

    // values of other reports keep their state
    if (desc->reportId == reportId) {
      uint32_t endBit = (bufIdx << 3) + bitIdx + (uint32_t)desc->reportSize * desc->reportCount;
      if (endBit <= (len << 3)) {
        hidParser.parseHidDataBlock(desc, buf, &bufIdx, &bitIdx, output, outputSize);
      } else {
        // report is shorter than expected
        if (numValues > 0) memset(output, neutralValue, numValues);
        bufIdx = len;
      }
      isKnownReport |= isJoystick;
    }

    if (outputIdx != NULL) *outputIdx += numValues;
  }

  if (isKnownReport) state.changed = true;
}

uint32_t HIDJoystickController::Init(uint32_t parent, uint32_t port, uint32_t lowspeed) {
  uint32_t rcode = HIDUniversal::Init(parent, port, lowspeed);
  if (rcode) return rcode;

  rcode = hidParser.parseDeviceDescriptor(bAddress, 0);
  if (rcode) {
    Release();
    rcode = USB_DEV_CONFIG_ERROR_DEVICE_NOT_SUPPORTED;
  } else {
    // forget values of the previous device
    state = HIDJoystickControllerState();
    state.changed = true;

    if (!is_joystick(hidParser.getUsageDescription(0))) {
      Release();
      rcode = USB_DEV_CONFIG_ERROR_DEVICE_NOT_SUPPORTED;
    }
  }
  return rcode;
}
