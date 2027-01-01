#include "PS2Mouse.h"

#define PS_MOUSE_CMD_RESET (0xFF)
#define PS_MOUSE_CMD_RESEND (0xFE)
#define PS_MOUSE_CMD_SET_DEFAULTS (0xF6)
#define PS_MOUSE_CMD_DISABLE_DATA_REPORTING (0xF5)
#define PS_MOUSE_CMD_ENABLE_DATA_REPORTING (0xF4)
#define PS_MOUSE_CMD_SET_SAMPLE_RATE (0xF3)
#define PS_MOUSE_CMD_GET_DEVICE_ID (0xF2)
#define PS_MOUSE_CMD_SET_REMOTE_MODE (0xF0)
#define PS_MOUSE_CMD_WRAP_MODE (0xEE)
#define PS_MOUSE_CMD_RESET_WRAP_MODE (0xEC)
#define PS_MOUSE_CMD_READ_DATA (0xEB)
#define PS_MOUSE_CMD_SET_STREAM_MODE (0xEA)
#define PS_MOUSE_CMD_STATUS_REQUEST (0xE9)
#define PS_MOUSE_CMD_SET_RESOLUTION (0xE8)
#define PS_MOUSE_CMD_SET_SCALING_2_TO_1 (0xE7)
#define PS_MOUSE_CMD_SET_SCALING_1_TO_1 (0xE6)

PS2Mouse::PS2Mouse(PS2Port* port) : PS2Device(port) {
  device_id = DEVICE_ID_MOUSE_STD;
  set_defaults();
}

uint8_t PS2Mouse::get_device_id() { return device_id; }

static int16_t add_movement_delta(int16_t value, int16_t delta) {
  int16_t result = value + delta;
  if (result > UINT8_MAX) return UINT8_MAX;
  if (result < -UINT8_MAX) return -UINT8_MAX;
  return result;
}

void PS2Mouse::set_defaults() {
  active_command = 0;
  streaming_mode = true;
  data_reporting = false;
  sample_rate = DEFAULT_SAMPLE_RATE;
  resolution = DEFAULT_RESOLUTION;
  scaling_2x1 = DEFAULT_SCALING_2X1;
  state_changed = false;
  movement_sending = false;
  clear_movement();
  sample_rate_history.clear();
}

void PS2Mouse::reset(bool send_ack) {
  // wheel mode is only left by a reset, not by 'set defaults'
  device_id = DEVICE_ID_MOUSE_STD;
  set_defaults();
  uint8_t packet[3];
  uint8_t idx = 0;
  if (send_ack) {
    packet[idx++] = ACK_CODE;
  }
  packet[idx++] = BAT_OK;
  packet[idx++] = device_id;
  send_toHost(packet, idx);
}

void PS2Mouse::update_state(MouseState const* const new_state, bool add_movement) {
  uint16_t d_x_scaled = abs(new_state->d_x);
  uint16_t d_y_scaled = abs(new_state->d_y);

  // assume input is max.resolution
  uint8_t res = resolution;
  while (res < MAX_RESOLUTION) {
    if (d_x_scaled > 1) d_x_scaled >>= 1;
    if (d_y_scaled > 1) d_y_scaled >>= 1;
    res <<= 1;
  }

  // keep movement which was not sent yet
  if (!add_movement) {
    clear_movement();
  }
  // nobody is listening
  if (data_reporting || !streaming_mode) {
    state.d_x =
        add_movement_delta(state.d_x, (new_state->d_x < 0) ? -d_x_scaled : d_x_scaled);
    state.d_y =
        add_movement_delta(state.d_y, (new_state->d_y < 0) ? -d_y_scaled : d_y_scaled);
    state.d_wheel = add_movement_delta(state.d_wheel, new_state->d_wheel);
  }
  memcpy(state.buttons, new_state->buttons, MouseState::NUM_BUTTONS);
  state_changed |= new_state->changed;
}

void PS2Mouse::task() {
  // wait until transmission is finished
  if (receiver.is_busy() || sender.is_busy()) {
    sample_timer.reset();
    return;
  }

  // data received
  if (receiver.has_data()) {
    uint8_t data_byte = receiver.pop_data();
    bool data_valid = receiver.is_data_valid();
    ps2_data_received(port->data_pin, data_byte, data_valid);  // debug logging
    // movement packet was interrupted -> send it again later
    if (movement_sending && (send_buffer_idx < send_buffer_len) &&
        (!data_valid || (data_byte != PS_MOUSE_CMD_RESEND))) {
      state.d_x = add_movement_delta(state.d_x, sent_state.d_x);
      state.d_y = add_movement_delta(state.d_y, sent_state.d_y);
      state.d_wheel = add_movement_delta(state.d_wheel, sent_state.d_wheel);
      state_changed = true;
      movement_sending = false;
    }
    // stop sending in case we currently are
    send_buffer_idx = send_buffer_len;
    // invoke command handlers
    if (data_valid) {
      if (active_command) {
        handle_active_command(data_byte);
      } else {
        handle_new_command(data_byte);
      }
    } else {
      // transmission error -> request resend
      send_toHost(&RESEND_CODE, 1);
    }
    return;
  }

  // check if we have anything to send
  if (send_buffer_idx < send_buffer_len) {
    uint8_t data_byte = send_buffer[send_buffer_idx++];
    ps2_data_sent(port->data_pin, data_byte);  // debug logging
    sender.begin_send(data_byte);
    return;
  }

  movement_sending = false;

  // wait until sample time has passed
  sample_timer.tick();
  if (sample_timer.getElapsedMillis() < (1000 / sample_rate)) {
    return;
  }

  // don't send movement data if
  if (!state_changed ||       // there is no change
      !streaming_mode ||      // or streaming mode is disabled
      !data_reporting ||      // or data reporting is disabled
      (active_command != 0))  // or an active command is being processed
  {
    return;
  }

  // send movement data
  uint8_t packet[4];
  uint8_t packet_len = build_movement_packet(scaling_2x1, packet);
  send_toHost(packet, packet_len);
  sent_state = state;
  movement_sending = true;
  state_changed = false;
  clear_movement();
  sample_timer.reset();
}

void PS2Mouse::handle_active_command(uint8_t data_byte) {
  // Arguments are always less than the lowest command code. Anything else means
  // the host started a new command instead (wrap mode echoes everything).
  if ((active_command != PS_MOUSE_CMD_WRAP_MODE) &&
      (data_byte >= PS_MOUSE_CMD_SET_SCALING_1_TO_1)) {
    active_command = 0;
    handle_new_command(data_byte);
    return;
  }

  switch (active_command) {
    // Wrap Mode
    case (PS_MOUSE_CMD_WRAP_MODE):
      switch (data_byte) {
        // Reset
        case PS_MOUSE_CMD_RESET:
          reset(true);
          active_command = 0;
          break;
        // Reset Wrap Mode
        case PS_MOUSE_CMD_RESET_WRAP_MODE:
          send_toHost(&ACK_CODE, 1);
          active_command = 0;
          break;
        // echo every other byte in wrap mode
        default:
          send_toHost(&data_byte, 1);
          break;
      }
      break;
    // Set resolution
    case (PS_MOUSE_CMD_SET_RESOLUTION):
      switch (data_byte) {
        // Reset
        case PS_MOUSE_CMD_RESET:
          reset(true);
          active_command = 0;
          break;
        default:
          resolution = (data_byte < 3) ? (1 << data_byte) : MAX_RESOLUTION;
          send_toHost(&ACK_CODE, 1);
          active_command = 0;
          break;
      }
      break;
    // Set sample rate
    case (PS_MOUSE_CMD_SET_SAMPLE_RATE):
      switch (data_byte) {
        // Reset
        case PS_MOUSE_CMD_RESET:
          reset(true);
          active_command = 0;
          break;
        default:
          sample_rate = (data_byte > 0) ? data_byte : DEFAULT_SAMPLE_RATE;
          sample_rate_history.enq(sample_rate);
          if (sample_rate_history.is_filled()) {
            // Intellimouse wheel mode
            if (sample_rate_history.get(0) == 200 &&
                sample_rate_history.get(1) == 100 &&
                sample_rate_history.get(2) == 80) {
              device_id = DEVICE_ID_MOUSE_WHEEL;
              sample_rate_history.clear();
            }
            // Intellimouse wheel + 5 button mode
            else if (sample_rate_history.get(0) == 200 &&
                     sample_rate_history.get(1) == 200 &&
                     sample_rate_history.get(2) == 80) {
              device_id = DEVICE_ID_MOUSE_WHEEL_5BUTTONS;
              sample_rate_history.clear();
            }
          }
          send_toHost(&ACK_CODE, 1);
          active_command = 0;
          break;
      }
      break;
    // Unknown active command
    default:
      active_command = 0;
      break;
  }
}

void PS2Mouse::handle_new_command(uint8_t data_byte) {
  uint8_t packet[5];  // prepare packet buffer
  uint8_t packet_len;

  // Reset sample rate buffer
  if (data_byte != PS_MOUSE_CMD_SET_SAMPLE_RATE) {
    sample_rate_history.clear();
  }

  switch (data_byte) {
    // Reset
    case PS_MOUSE_CMD_RESET:
      reset(true);
      break;
    // Resend
    case PS_MOUSE_CMD_RESEND:
      resend();
      break;
    // Set defaults
    case PS_MOUSE_CMD_SET_DEFAULTS:
      set_defaults();
      send_toHost(&ACK_CODE, 1);
      break;
    // Get Device ID
    case PS_MOUSE_CMD_GET_DEVICE_ID:
      packet[0] = ACK_CODE;
      packet[1] = device_id;
      send_toHost(packet, 2);
      break;
    // Set Stream Mode
    case PS_MOUSE_CMD_SET_STREAM_MODE:
      streaming_mode = true;
      send_toHost(&ACK_CODE, 1);
      break;
    // Set Remote Mode
    case PS_MOUSE_CMD_SET_REMOTE_MODE:
      streaming_mode = false;
      send_toHost(&ACK_CODE, 1);
      break;
    // Set Wrap Mode
    case PS_MOUSE_CMD_WRAP_MODE:
      active_command = data_byte;
      send_toHost(&ACK_CODE, 1);
      break;
    // Set scaling 1:1
    case PS_MOUSE_CMD_SET_SCALING_1_TO_1:
      scaling_2x1 = false;
      send_toHost(&ACK_CODE, 1);
      break;
    // Set scaling 2:1
    case PS_MOUSE_CMD_SET_SCALING_2_TO_1:
      scaling_2x1 = true;
      send_toHost(&ACK_CODE, 1);
      break;
    // Set resolution
    case PS_MOUSE_CMD_SET_RESOLUTION:
      active_command = data_byte;
      send_toHost(&ACK_CODE, 1);
      break;
    // Set sample rate
    case PS_MOUSE_CMD_SET_SAMPLE_RATE:
      active_command = data_byte;
      send_toHost(&ACK_CODE, 1);
      break;
    // Enable Data Reporting
    case PS_MOUSE_CMD_ENABLE_DATA_REPORTING:
      data_reporting = true;
      send_toHost(&ACK_CODE, 1);
      break;
    // Disable Data Reporting
    case PS_MOUSE_CMD_DISABLE_DATA_REPORTING:
      data_reporting = false;
      movement_sending = false;
      clear_movement();
      send_toHost(&ACK_CODE, 1);
      break;
    // Status request
    case PS_MOUSE_CMD_STATUS_REQUEST:
      packet[0] = ACK_CODE;
      packet_len = build_status_packet(&packet[1]);
      send_toHost(packet, packet_len + 1);
      break;
    // Read Data
    case PS_MOUSE_CMD_READ_DATA:
      packet[0] = ACK_CODE;
      packet_len = build_movement_packet(false, &packet[1]);
      state_changed = false;
      clear_movement();
      send_toHost(packet, packet_len + 1);
      break;
    // Unknown command -> request resend
    default:
      send_toHost(&RESEND_CODE, 1);
      break;
  }
}

uint8_t PS2Mouse::build_status_packet(uint8_t* packet) {
  packet[0] = 0;
  // resolution is reported as 0..3 (1, 2, 4, 8 counts/mm)
  packet[1] = 0;
  while ((packet[1] < 3) && ((1 << packet[1]) < resolution)) ++packet[1];
  packet[2] = sample_rate;

  if (!streaming_mode) packet[0] |= (1 << 6);
  if (data_reporting) packet[0] |= (1 << 5);
  if (scaling_2x1) packet[0] |= (1 << 4);
  if (state.buttons[0] > 0) packet[0] |= (1 << 2);
  if (state.buttons[2] > 0) packet[0] |= (1 << 1);
  if (state.buttons[1] > 0) packet[0] |= (1 << 0);

  return 3;  // return packet length
}

uint8_t PS2Mouse::build_movement_packet(boolean use_2x1_scaling, uint8_t* packet) {
  int16_t d_x = state.d_x;
  int16_t d_y = -state.d_y;          // y is inverted
  int16_t d_wheel = -state.d_wheel;  // wheel is inverted

  if (use_2x1_scaling) {
    d_x = apply_2x1_scaling(d_x);
    d_y = apply_2x1_scaling(d_y);
  }

  packet[0] = 1 << 3;  // bit3 is always 1
  packet[1] = (uint8_t)(d_x & 0xFF);
  packet[2] = (uint8_t)(d_y & 0xFF);

  if (abs(d_y) > UINT8_MAX) packet[0] |= (1 << 7);
  if (abs(d_x) > UINT8_MAX) packet[0] |= (1 << 6);
  if (d_y & 0x100) packet[0] |= (1 << 5);
  if (d_x & 0x100) packet[0] |= (1 << 4);
  if (state.buttons[2] > 0) packet[0] |= (1 << 2);
  if (state.buttons[1] > 0) packet[0] |= (1 << 1);
  if (state.buttons[0] > 0) packet[0] |= (1 << 0);

  // include scroll wheel state
  if (device_id >= DEVICE_ID_MOUSE_WHEEL) {
    if (d_wheel > 7) {
      d_wheel = 7;
    } else if (d_wheel < -8) {
      d_wheel = -8;
    }
    packet[3] = (uint8_t)(d_wheel & 0xFF);
  }

  // include button 4+5 state
  if (device_id >= DEVICE_ID_MOUSE_WHEEL_5BUTTONS) {
    packet[3] &= 0x0F;  // clear top 4 bits
    if (state.buttons[3] > 0) packet[3] |= (1 << 4);
    if (state.buttons[4] > 0) packet[3] |= (1 << 5);
  }

  return device_id >= DEVICE_ID_MOUSE_WHEEL ? 4 : 3;  // return packet length
}

void PS2Mouse::clear_movement() {
  state.d_x = 0;
  state.d_y = 0;
  state.d_wheel = 0;
}

int16_t PS2Mouse::apply_2x1_scaling(int16_t movement) {
  uint16_t abs_result = abs(movement);

  // scaling=2:1 table
  switch (abs_result) {
    case 0:
      abs_result = 0;
      break;
    case 1:
    case 2:
      abs_result = 1;
      break;
    case 3:
      abs_result = 3;
      break;
    case 4:
      abs_result = 6;
      break;
    case 5:
      abs_result = 9;
      break;
    default:
      abs_result <<= 1;
      break;
  }

  if (abs_result > UINT8_MAX) {
    abs_result = UINT8_MAX;
  }

  return (movement < 0) ? -abs_result : abs_result;
}
