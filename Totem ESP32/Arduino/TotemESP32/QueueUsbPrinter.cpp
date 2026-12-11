#include "QueueUsbPrinter.h"

#include "soc/soc_caps.h"
#if !SOC_USB_OTG_SUPPORTED
#error "USB ESC/POS host printing requires ESP32-S3 USB OTG support."
#endif

#include "usb/usb_host.h"
#include "usb/usb_helpers.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

extern "C" void USBHostBoardInit(void);

namespace {
constexpr uint16_t EPSON_VENDOR_ID = 0x04B8;
constexpr size_t USB_CHUNK_SIZE = 1024;
constexpr int MAX_TRACKED_DEVICES = 4;

usb_host_client_handle_t clientHandle = nullptr;
usb_device_handle_t openDevices[MAX_TRACKED_DEVICES] = {};
usb_device_handle_t printerHandle = nullptr;
uint8_t printerInterface = 0;
uint8_t printerEndpointOut = 0;
uint16_t printerVendor = 0;
uint16_t printerProduct = 0;
bool printerClaimed = false;
bool hostStarted = false;
bool transferResult = false;
bool transferComplete = false;
bool transferWaiter = false;
usb_transfer_t* pendingTransfer = nullptr;
SemaphoreHandle_t transferDone = nullptr;
SemaphoreHandle_t printMutex = nullptr;
portMUX_TYPE printerMux = portMUX_INITIALIZER_UNLOCKED;

static bool acceptDevice(const usb_device_desc_t*, uint8_t* configValue) {
  if (configValue) *configValue = 1;
  return true;
}

static void transferCallback(usb_transfer_t* transfer) {
  bool abandoned = false;
  portENTER_CRITICAL(&printerMux);
  transferResult = transfer->status == USB_TRANSFER_STATUS_COMPLETED &&
                   transfer->actual_num_bytes == transfer->num_bytes;
  transferComplete = true;
  abandoned = !transferWaiter;
  if (abandoned && pendingTransfer == transfer) pendingTransfer = nullptr;
  portEXIT_CRITICAL(&printerMux);

  if (abandoned) usb_host_transfer_free(transfer);
  else xSemaphoreGive(transferDone);
}

static void closeDevice(usb_device_handle_t device) {
  if (!device || !clientHandle) return;
  if (printerHandle == device && printerClaimed) {
    usb_host_interface_release(clientHandle, device, printerInterface);
  }
  usb_host_device_close(clientHandle, device);
  portENTER_CRITICAL(&printerMux);
  if (printerHandle == device) {
    printerHandle = nullptr;
    printerEndpointOut = 0;
    printerClaimed = false;
    printerVendor = 0;
    printerProduct = 0;
  }
  for (int i = 0; i < MAX_TRACKED_DEVICES; ++i) {
    if (openDevices[i] == device) openDevices[i] = nullptr;
  }
  portEXIT_CRITICAL(&printerMux);
}

static void deviceAdded(uint8_t address) {
  usb_device_handle_t device = nullptr;
  if (usb_host_device_open(clientHandle, address, &device) != ESP_OK) return;

  const usb_device_desc_t* deviceDesc = nullptr;
  usb_device_info_t info = {};
  if (usb_host_get_device_descriptor(device, &deviceDesc) != ESP_OK || !deviceDesc ||
      usb_host_device_info(device, &info) != ESP_OK) {
    usb_host_device_close(clientHandle, device);
    return;
  }

  const usb_config_desc_t* config = nullptr;
  if (usb_host_get_active_config_descriptor(device, &config) != ESP_OK || !config) {
    usb_host_device_close(clientHandle, device);
    return;
  }

  uint8_t foundInterface = 0;
  uint8_t foundAlt = 0;
  uint8_t foundEndpoint = 0;
  bool found = false;
  const bool allowVendorClass = deviceDesc->idVendor == EPSON_VENDOR_ID;
  const int totalLength = config->wTotalLength;
  int offset = 0;
  const usb_standard_desc_t* descriptor = reinterpret_cast<const usb_standard_desc_t*>(config);
  while ((descriptor = usb_parse_next_descriptor(descriptor, totalLength, &offset)) != nullptr) {
    if (descriptor->bDescriptorType != USB_B_DESCRIPTOR_TYPE_INTERFACE) continue;
    const auto* intf = reinterpret_cast<const usb_intf_desc_t*>(descriptor);
    if (intf->bInterfaceClass != USB_CLASS_PRINTER && !allowVendorClass) continue;

    for (uint8_t index = 0; index < intf->bNumEndpoints; ++index) {
      const usb_ep_desc_t* ep = usb_parse_endpoint_descriptor_by_index(
          intf, index, totalLength, nullptr);
      if (ep && USB_EP_DESC_GET_XFERTYPE(ep) == USB_TRANSFER_TYPE_BULK &&
          USB_EP_DESC_GET_EP_DIR(ep) == 0) {
        foundInterface = intf->bInterfaceNumber;
        foundAlt = intf->bAlternateSetting;
        foundEndpoint = ep->bEndpointAddress;
        found = true;
        break;
      }
    }
    if (found) break;
  }

  if (!found || usb_host_interface_claim(clientHandle, device, foundInterface, foundAlt) != ESP_OK) {
    usb_host_device_close(clientHandle, device);
    return;
  }

  portENTER_CRITICAL(&printerMux);
  if (printerHandle != nullptr) {
    portEXIT_CRITICAL(&printerMux);
    usb_host_interface_release(clientHandle, device, foundInterface);
    usb_host_device_close(clientHandle, device);
    return;
  }
  int freeSlot = -1;
  for (int i = 0; i < MAX_TRACKED_DEVICES; ++i) {
    if (!openDevices[i]) { freeSlot = i; break; }
  }
  if (freeSlot >= 0) {
    openDevices[freeSlot] = device;
    printerHandle = device;
    printerInterface = foundInterface;
    printerEndpointOut = foundEndpoint;
    printerVendor = deviceDesc->idVendor;
    printerProduct = deviceDesc->idProduct;
    printerClaimed = true;
  }
  portEXIT_CRITICAL(&printerMux);

  if (freeSlot < 0) {
    usb_host_interface_release(clientHandle, device, foundInterface);
    usb_host_device_close(clientHandle, device);
    return;
  }
  Serial0.printf("USB impressora %04X:%04X, endpoint OUT 0x%02X\n",
                 printerVendor, printerProduct, printerEndpointOut);
}

static void clientEvent(const usb_host_client_event_msg_t* message, void*) {
  if (message->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
    deviceAdded(message->new_dev.address);
  } else if (message->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {
    closeDevice(message->dev_gone.dev_hdl);
    Serial0.println("USB impressora removida");
  }
}

static void usbDaemonTask(void*) {
  while (true) {
    uint32_t flags = 0;
    usb_host_lib_handle_events(portMAX_DELAY, &flags);
    if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) usb_host_device_free_all();
  }
}

static void usbClientTask(void*) {
  while (true) usb_host_client_handle_events(clientHandle, portMAX_DELAY);
}
}  // namespace

bool queueUsbPrinterBegin() {
  if (hostStarted) return true;
  USBHostBoardInit();
  transferDone = xSemaphoreCreateBinary();
  printMutex = xSemaphoreCreateMutex();
  if (!transferDone || !printMutex) return false;

  usb_host_config_t hostConfig = {};
  hostConfig.intr_flags = ESP_INTR_FLAG_LEVEL1;
#if CONFIG_USB_HOST_ENABLE_ENUM_FILTER_CALLBACK
  hostConfig.enum_filter_cb = acceptDevice;
#endif
  const esp_err_t installResult = usb_host_install(&hostConfig);
  if (installResult != ESP_OK) {
    Serial0.printf("USB host install: %s\n", esp_err_to_name(installResult));
    return false;
  }

  usb_host_client_config_t clientConfig = {};
  clientConfig.is_synchronous = false;
  clientConfig.max_num_event_msg = 8;
  clientConfig.async.client_event_callback = clientEvent;
  clientConfig.async.callback_arg = nullptr;
  const esp_err_t registerResult = usb_host_client_register(&clientConfig, &clientHandle);
  if (registerResult != ESP_OK) {
    Serial0.printf("USB host client: %s\n", esp_err_to_name(registerResult));
    return false;
  }

  xTaskCreate(usbDaemonTask, "mdi_usb_daemon", 4096, nullptr, 2, nullptr);
  xTaskCreate(usbClientTask, "mdi_usb_client", 6144, nullptr, 3, nullptr);
  hostStarted = true;
  Serial0.println("USB OTG host pronto; aguardando impressora ESC/POS");
  return true;
}

bool queueUsbPrinterConnected() {
  portENTER_CRITICAL(&printerMux);
  const bool connected = printerHandle != nullptr && printerEndpointOut != 0 && printerClaimed;
  portEXIT_CRITICAL(&printerMux);
  return connected;
}

String queueUsbPrinterInfo() {
  portENTER_CRITICAL(&printerMux);
  const bool connected = printerHandle != nullptr && printerEndpointOut != 0 && printerClaimed;
  const uint16_t vendor = printerVendor;
  const uint16_t product = printerProduct;
  portEXIT_CRITICAL(&printerMux);
  if (!hostStarted) return "USB Host não iniciou";
  if (!connected) return "Aguardando impressora USB ESC/POS";
  char text[72];
  snprintf(text, sizeof(text), "Conectada · VID:PID %04X:%04X", vendor, product);
  return String(text);
}

bool queueUsbPrinterWrite(const uint8_t* bytes, size_t length) {
  if (!bytes || length == 0 || !queueUsbPrinterConnected() || !printMutex) return false;
  if (xSemaphoreTake(printMutex, pdMS_TO_TICKS(1000)) != pdTRUE) return false;

  bool success = true;
  size_t offset = 0;
  while (offset < length) {
    if (!queueUsbPrinterConnected()) { success = false; break; }
    const size_t count = min(USB_CHUNK_SIZE, length - offset);
    usb_transfer_t* transfer = nullptr;
    if (usb_host_transfer_alloc(count, 0, &transfer) != ESP_OK || !transfer) {
      success = false;
      break;
    }
    memcpy(transfer->data_buffer, bytes + offset, count);
    transfer->device_handle = printerHandle;
    transfer->bEndpointAddress = printerEndpointOut;
    transfer->num_bytes = static_cast<int>(count);
    transfer->callback = transferCallback;
    transfer->context = nullptr;

    while (xSemaphoreTake(transferDone, 0) == pdTRUE) {}
    portENTER_CRITICAL(&printerMux);
    pendingTransfer = transfer;
    transferComplete = false;
    transferWaiter = true;
    portEXIT_CRITICAL(&printerMux);

    if (usb_host_transfer_submit(transfer) != ESP_OK) {
      portENTER_CRITICAL(&printerMux);
      pendingTransfer = nullptr;
      transferWaiter = false;
      portEXIT_CRITICAL(&printerMux);
      usb_host_transfer_free(transfer);
      success = false;
      break;
    }

    if (xSemaphoreTake(transferDone, pdMS_TO_TICKS(8000)) != pdTRUE) {
      bool completed = false;
      portENTER_CRITICAL(&printerMux);
      completed = transferComplete;
      transferWaiter = false;
      if (completed && pendingTransfer == transfer) pendingTransfer = nullptr;
      portEXIT_CRITICAL(&printerMux);
      if (completed) {
        success = transferResult;
        usb_host_transfer_free(transfer);
      } else {
        // Completion callback owns and frees an abandoned transfer.
        success = false;
      }
      break;
    }

    portENTER_CRITICAL(&printerMux);
    success = transferResult;
    transferWaiter = false;
    if (pendingTransfer == transfer) pendingTransfer = nullptr;
    portEXIT_CRITICAL(&printerMux);
    usb_host_transfer_free(transfer);
    if (!success) break;
    offset += count;
  }

  xSemaphoreGive(printMutex);
  return success;
}
