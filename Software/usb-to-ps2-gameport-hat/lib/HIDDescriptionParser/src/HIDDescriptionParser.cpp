#include "HIDDescriptionParser.h"

HIDDescriptionParser::HIDDescriptionParser(USBHost *usb) : usb(usb){};

uint8_t HIDDescriptionParser::getUsageDescriptionCount() {
  return usageDescriptionCount;
}

HIDReportUsageDescription const *const HIDDescriptionParser::getUsageDescription(
    uint8_t idx) {
  return &usageDescriptions[idx % MAX_USAGE_DESCRIPTIONS];
}

static uint8_t scale_value(uint16_t value,
                           HIDReportUsageDescription const *const description);

uint32_t HIDDescriptionParser::parseHidDataBlock(
    HIDReportUsageDescription const *const description, uint8_t const *const input,
    uint32_t *const inputIdx, uint8_t *const bitIdx, uint8_t *const output,
    uint32_t outputSize) {
  uint32_t outputLen = 0;

  // in case of placeholder -> skip all of its bits
  if (description->placeholder) {
    uint32_t bits = *bitIdx + (uint32_t)description->reportSize * description->reportCount;
    *inputIdx = (*inputIdx) + (bits >> 3);
    *bitIdx = bits & 0x7;
    return 0;
  }

  for (uint8_t idx = 0; idx < description->reportCount; idx++) {
    uint16_t curValue = 0;
    uint8_t bitsRemaining = description->reportSize;
    for (; bitsRemaining > 0; bitsRemaining--) {
      uint8_t bitPos = description->reportSize - bitsRemaining;
      // only the lower 16 bits are supported
      if ((bitPos < 16) && (input[*inputIdx] & (1 << *bitIdx))) {
        curValue |= 1U << bitPos;
      }
      if (*bitIdx >= 7) {
        *bitIdx = 0;
        *inputIdx = (*inputIdx) + 1;
      } else {
        *bitIdx = *bitIdx + 1;
      }
    }
    if (outputLen < outputSize) {
      if (description->usage != 0x39) { /* do not scale HATs */
        output[outputLen] = scale_value(curValue, description);
      } else {
        // 0xFF if not pressed
        int32_t direction = (int32_t)curValue - description->logicalMinimum;
        bool pressed = (direction >= 0) && ((int32_t)curValue <= description->logicalMaximum);
        output[outputLen] = pressed ? min(direction, 0xFF) : 0xFF;
      }
      ++outputLen;
    }
  }

  return outputLen;
}

uint32_t HIDDescriptionParser::parseDeviceDescriptor(uint8_t address,
                                                     uint8_t endpoint) {
  static const uint16_t BUFFER_SIZE = 128;
  static const uint16_t REPORT_DESC_BUFFER_SIZE = 512;
  uint8_t receiveBuffer[BUFFER_SIZE] __attribute__((aligned(4)));
  uint8_t hidRepDescBuffer[REPORT_DESC_BUFFER_SIZE] __attribute__((aligned(4)));
  uint8_t rcode;

  // reset usage descriptors
  usageDescriptionCount = 0;
  for (uint8_t idx = 0; idx < MAX_USAGE_DESCRIPTIONS; idx++) {
    memset(&usageDescriptions[idx], 0, sizeof(HIDReportUsageDescription));
  }

  rcode = usb->getDevDescr(address, endpoint, sizeof(USB_DEVICE_DESCRIPTOR),
                           (uint8_t *)receiveBuffer);
  if (rcode) return rcode;

  USB_DEVICE_DESCRIPTOR *devDesc =
      reinterpret_cast<USB_DEVICE_DESCRIPTOR *>(receiveBuffer);

  USBTRACE("USB_DEVICE_DESCRIPTOR\r\n");
  USBTRACE2("bLength=", devDesc->bLength);
  USBTRACE2("bDescriptorType=", devDesc->bDescriptorType);
  USBTRACE2("bDeviceClass=", devDesc->bDeviceClass);
  USBTRACE2("idVendor=", devDesc->idVendor);
  USBTRACE2("idProduct=", devDesc->idProduct);
  USBTRACE2("bNumConfigurations=", devDesc->bNumConfigurations);
  USBTRACE("\r\n");

  // NOTE: receiveBuffer is reused below
  uint8_t numConfigurations = devDesc->bNumConfigurations;

  for (uint8_t configIdx = 0; configIdx < numConfigurations; configIdx++) {
    rcode =
        usb->getConfDescr(address, endpoint, sizeof(USB_CONFIGURATION_DESCRIPTOR),
                          configIdx, (uint8_t *)receiveBuffer);
    if (rcode) return rcode;

    USB_CONFIGURATION_DESCRIPTOR *confDesc =
        reinterpret_cast<USB_CONFIGURATION_DESCRIPTOR *>(receiveBuffer);

    USBTRACE("USB_CONFIGURATION_DESCRIPTOR\r\n");
    USBTRACE2("bLength=", confDesc->bLength);
    USBTRACE2("bDescriptorType=", confDesc->bDescriptorType);
    USBTRACE2("wTotalLength=", confDesc->wTotalLength);
    USBTRACE2("bNumInterfaces=", confDesc->bNumInterfaces);
    USBTRACE("\r\n");

    uint16_t totalLength = min(confDesc->wTotalLength, BUFFER_SIZE);
    rcode =
        usb->getConfDescr(address, endpoint, totalLength, configIdx, receiveBuffer);
    if (rcode) return rcode;

    uint8_t hidInterfaceNumber = 0;

    USB_INTERFACE_DESCRIPTOR *interfaceDesc;
    USB_HID_DESCRIPTOR *hidDesc;
    HID_CLASS_DESCRIPTOR_LEN_AND_TYPE *hidClassDesc;

    uint8_t bufferIdx = confDesc->bLength;
    while ((bufferIdx + 2) < totalLength) {
      uint8_t descLen = receiveBuffer[bufferIdx];
      uint8_t descType = receiveBuffer[bufferIdx + 1];
      if (descLen < 2) break;                          // invalid descriptor
      if ((bufferIdx + descLen) > totalLength) break;  // not enough memory

      switch (descType) {
        case USB_DESCRIPTOR_INTERFACE: {
          interfaceDesc = reinterpret_cast<USB_INTERFACE_DESCRIPTOR *>(
              &receiveBuffer[bufferIdx]);

          USBTRACE("USB_INTERFACE_DESCRIPTOR\r\n");
          USBTRACE2("bLength=", interfaceDesc->bLength);
          USBTRACE2("bDescriptorType=", interfaceDesc->bDescriptorType);
          USBTRACE2("bInterfaceNumber=", interfaceDesc->bInterfaceNumber);
          USBTRACE2("bNumEndpoints=", interfaceDesc->bNumEndpoints);
          USBTRACE2("bInterfaceClass=", interfaceDesc->bInterfaceClass);
          USBTRACE("\r\n");

          if (interfaceDesc->bInterfaceClass == USB_CLASS_CODE_HID) {
            hidInterfaceNumber = interfaceDesc->bInterfaceNumber;
          }
          break;
        }
        case HID_DESCRIPTOR_HID: {
          hidDesc =
              reinterpret_cast<USB_HID_DESCRIPTOR *>(&receiveBuffer[bufferIdx]);

          USBTRACE("USB_HID_DESCRIPTOR\r\n");
          USBTRACE2("bLength=", hidDesc->bLength);
          USBTRACE2("bDescriptorType=", hidDesc->bDescriptorType);
          USBTRACE2("bNumDescriptors=", hidDesc->bNumDescriptors);
          USBTRACE("\r\n");

          for (uint8_t hidClassDescIdx = 0;
               hidClassDescIdx < hidDesc->bNumDescriptors; hidClassDescIdx++) {
            hidClassDesc = reinterpret_cast<HID_CLASS_DESCRIPTOR_LEN_AND_TYPE *>(
                &receiveBuffer[bufferIdx + 6 +
                               (hidClassDescIdx *
                                sizeof(HID_CLASS_DESCRIPTOR_LEN_AND_TYPE))]);

            USBTRACE("HID_CLASS_DESCRIPTOR\r\n");
            USBTRACE2("bDescrType=", hidClassDesc->bDescrType);
            USBTRACE2("wDescriptorLength=", hidClassDesc->wDescriptorLength);
            USBTRACE("\r\n");

            if (hidClassDesc->bDescrType != HID_DESCRIPTOR_REPORT) {
              break;
            }
            // read (1) using a standard (00) transmission
            // and query an interface (00001)
            uint8_t requestType = 0x81;
            uint8_t request = GET_DESCRIPTOR;
            uint16_t responseLen = min(hidClassDesc->wDescriptorLength, REPORT_DESC_BUFFER_SIZE);
            rcode = usb->ctrlReq(address, endpoint, requestType, request,
                                 hidInterfaceNumber, HID_DESCRIPTOR_REPORT,
                                 hidInterfaceNumber, responseLen, 0,
                                 hidRepDescBuffer, NULL);
            if (rcode) return rcode;

            USBTRACE("HID_DESCRIPTOR_REPORT (BUFFER)\r\n");
            for (uint16_t i = 0; i < responseLen; i++) {
              D_PrintHex(hidRepDescBuffer[i], 0x80);
              if (((i + 1) % 16) == 0) {
                USBTRACE("\r\n");
              } else {
                USBTRACE(" ");
              }
            }
            USBTRACE("\r\n");

            parseReportDescriptor(hidRepDescBuffer, responseLen);
          }
          break;
        }
        default: {  // ignore other descriptors
          break;
        }
      }
      bufferIdx += descLen;
    }
  }

  return 0;
}

void HIDDescriptionParser::parseReportDescriptor(uint8_t const *const buffer, uint16_t length) {
  // global items, valid until changed
  struct {
    uint16_t usagePage;
    int32_t logicalMinimum;
    int32_t logicalMaximum;
    uint16_t physicalMinimum;
    uint16_t physicalMaximum;
    uint8_t reportSize;
    uint8_t reportCount;
    uint8_t reportId;
  } global = {0, 0, 0, 0, 0, 0, 1, 0}, global_stack = global;

  // local items, only valid for the next main item
  uint16_t usage = 0;
  uint16_t usageMinimum = 0;
  uint16_t usageMaximum = 0;

  uint16_t applicationPage = 0;
  uint16_t applicationUsage = 0;

  uint16_t idx = 0;
  while (idx < length) {
    uint8_t key = buffer[idx++];

    // long items are not used by any device class -> skip
    if (key == 0xFE) {
      if (idx >= length) break;
      idx += buffer[idx] + 2;
      continue;
    }

    // items have 0, 1, 2 or 4 bytes of data
    uint8_t size = key & 0x03;
    if (size == 3) size = 4;
    if ((idx + size) > length) break;  // incomplete item

    uint32_t value = 0;
    for (uint8_t i = 0; i < size; i++) {
      value |= (uint32_t)buffer[idx + i] << (i << 3);
    }
    int32_t signedValue = (size == 1)   ? (int8_t)value
                          : (size == 2) ? (int16_t)value
                                        : (int32_t)value;
    idx += size;

    bool isMainItem = false;
    switch (key & 0xFC) {
      //
      // Global items
      //
      case 0x04:  // usage page
        global.usagePage = value;
        break;
      case 0x14:  // logical minimum
        global.logicalMinimum = signedValue;
        break;
      case 0x24:  // logical maximum
        global.logicalMaximum = value;
        break;
      case 0x34:  // physical minimum
        global.physicalMinimum = value;
        break;
      case 0x44:  // physical maximum
        global.physicalMaximum = value;
        break;
      case 0x74:  // report size
        global.reportSize = value;
        break;
      case 0x84:  // report ID
        global.reportId = value;
        break;
      case 0x94:  // report count
        global.reportCount = value;
        break;
      case 0xA4:  // push
        global_stack = global;
        break;
      case 0xB4:  // pop
        global = global_stack;
        break;
      //
      // Local items
      //
      case 0x08:  // usage
        usage = value;
        break;
      case 0x18:  // usage minimum
        usageMinimum = value;
        break;
      case 0x28:  // usage maximum
        usageMaximum = value;
        break;
      //
      // Main items
      //
      case 0xA0:  // collection
        isMainItem = true;
        if (value == 0x01) {  // application
          applicationPage = global.usagePage;
          applicationUsage = usage;
        }
        break;
      case 0x80: {  // input
        isMainItem = true;

        int32_t logicalMaximum = global.logicalMaximum;
        // maximum is only signed if minimum is negative
        if ((global.logicalMinimum < 0) && (logicalMaximum > INT8_MAX) &&
            (global.reportSize <= 8)) {
          logicalMaximum = (int8_t)logicalMaximum;
        }

        if (usageDescriptionCount < MAX_USAGE_DESCRIPTIONS) {
          HIDReportUsageDescription *desc = &usageDescriptions[usageDescriptionCount++];
          desc->reportId = global.reportId;
          desc->applicationPage = applicationPage;
          desc->applicationUsage = applicationUsage;
          desc->usagePage = global.usagePage;
          desc->usage = (usage > 0) ? usage : usageMinimum;
          desc->logicalMinimum = global.logicalMinimum;
          desc->logicalMaximum = logicalMaximum;
          desc->physicalMinimum = global.physicalMinimum;
          desc->physicalMaximum = global.physicalMaximum;
          desc->usageMinimum = usageMinimum;
          desc->usageMaximum = usageMaximum;
          desc->reportSize = global.reportSize;
          desc->reportCount = global.reportCount;
          desc->placeholder = value & 1;

          USBTRACE("USB HID USAGE DESCRIPTOR\r\n");
          USBTRACE2("reportId=", desc->reportId);
          USBTRACE2("usagePage=", desc->usagePage);
          USBTRACE2("usage=", desc->usage);
          USBTRACE2("logicalMinimum=", desc->logicalMinimum);
          USBTRACE2("logicalMaximum=", desc->logicalMaximum);
          USBTRACE2("physicalMinimum=", desc->physicalMinimum);
          USBTRACE2("physicalMaximum=", desc->physicalMaximum);
          USBTRACE2("usageMinimum=", desc->usageMinimum);
          USBTRACE2("usageMaximum=", desc->usageMaximum);
          USBTRACE2("reportSize=", desc->reportSize);
          USBTRACE2("reportCount=", desc->reportCount);
          USBTRACE2("placeholder=", desc->placeholder);
          USBTRACE("\r\n");
        }
        break;
      }
      case 0x90:  // output
      case 0xB0:  // feature
      case 0xC0:  // end collection
        isMainItem = true;
        break;
    }

    if (isMainItem) {
      usage = 0;
      usageMinimum = 0;
      usageMaximum = 0;
    }
  }
}

static uint8_t scale_value(uint16_t value,
                           HIDReportUsageDescription const *const description) {
  int32_t logicalMinimum = description->logicalMinimum;
  int32_t logicalMaximum = description->logicalMaximum;
  int32_t signedValue = value;
  uint32_t scaleFactor;
  uint32_t scaledValue;

  // no usable range -> use all bits
  if (logicalMaximum <= logicalMinimum) {
    logicalMinimum = 0;
    logicalMaximum = (description->reportSize < 16) ? (1L << description->reportSize) - 1 : UINT16_MAX;
  }

  // sign-extend value if range is signed
  if ((logicalMinimum < 0) && (description->reportSize > 0) && (description->reportSize <= 16) &&
      (value & (1UL << (description->reportSize - 1)))) {
    signedValue -= (1L << description->reportSize);
  }

  if (signedValue < logicalMinimum) signedValue = logicalMinimum;
  if (signedValue > logicalMaximum) signedValue = logicalMaximum;

  scaleFactor = (logicalMaximum - logicalMinimum) + 1;
  scaledValue = (((uint32_t)(signedValue - logicalMinimum) * UINT8_MAX) + (scaleFactor >> 1)) /
                scaleFactor;

  return (uint8_t)scaledValue;
}
