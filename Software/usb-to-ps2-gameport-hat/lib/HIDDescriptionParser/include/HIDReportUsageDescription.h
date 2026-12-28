#ifndef _HID_REPORT_USAGE_DESCRIPTION_H_
#define _HID_REPORT_USAGE_DESCRIPTION_H_

#include <Arduino.h>

struct HIDReportUsageDescription {
  uint8_t reportId;           // 0 if device does not use report IDs
  uint16_t applicationPage;   // usage page of the application collection
  uint16_t applicationUsage;  // usage of the application collection
  uint16_t usagePage;
  uint16_t usage;
  int32_t logicalMinimum;
  int32_t logicalMaximum;
  uint16_t physicalMinimum;
  uint16_t physicalMaximum;
  uint16_t usageMinimum;
  uint16_t usageMaximum;
  uint8_t reportSize;
  uint8_t reportCount;
  uint8_t placeholder;
};

#endif  // _HID_REPORT_USAGE_DESCRIPTION_H_
