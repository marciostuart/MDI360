#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>

bool queueUsbPrinterBegin();
bool queueUsbPrinterConnected();
String queueUsbPrinterInfo();
bool queueUsbPrinterWrite(const uint8_t* bytes, size_t length);
