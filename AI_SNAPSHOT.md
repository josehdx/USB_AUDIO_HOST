# USB_AUDIO_HOST — Project Snapshot (stack=Arduino / PlatformIO, mode=sliced)

## Project Overview & Stack Summary

- **Repository:** `USB_AUDIO_HOST`
- **Detected Stack:** `Arduino / PlatformIO` (`arduino`)
- **Tracked/Text Files Scanned:** `9` files (9.9 KB excluding build/cache/binary/secrets)
- **Top File Types:** `(no ext)` (4), `.txt` (1), `.ini` (1), `.defaults` (1), `.yml` (1), `.cpp` (1)

## Git Status, Recent Commits & Redacted Env
```

-- git log -n 8 --oneline --
e50942d initial commit
```

## Project File Tree (Filtered)
```
  .gitignore                                                        130 bytes
  CMakeLists.txt                                                    112 bytes
  platformio.ini                                                    415 bytes
  sdkconfig.defaults                                                283 bytes
  include/README                                                   1264 bytes
  lib/README                                                       1054 bytes
  src/idf_component.yml                                              29 bytes
  src/main.cpp                                                     6354 bytes
  test/README                                                       518 bytes
```

## Source & Config Snapshot (3/3 files, mode=sliced)
### `platformio.ini` (415 bytes, 12 lines)
```ini
    1: [env:bpi_leaf_s3]
    2: platform = https://github.com/pioarduino/platform-espressif32/releases/download/55.03.39/platform-espressif32.zip
    3: board = bpi_leaf_s3
    4: framework = arduino
    5: monitor_speed = 115200
    6: upload_protocol = esptool
    7: upload_port = /dev/cu.usbserial-210
    8: monitor_port = /dev/cu.usbserial-210  ; <--- ADD THIS LINE
    9: build_flags = 
   10:     -D CORE_DEBUG_LEVEL=3
   11:     -D ARDUINO_USB_MODE=0
   12:     -D ARDUINO_USB_CDC_ON_BOOT=0
```

### `CMakeLists.txt` (112 bytes, 3 lines)
```
    1: cmake_minimum_required(VERSION 3.16.0)
    2: include($ENV{IDF_PATH}/tools/cmake/project.cmake)
    3: project(usb_audio_host)
```

### `src/main.cpp` (6354 bytes, 173 lines)
```cpp
    1: /* v1.5 - USB Device Opening & Descriptor Extraction */
    2: #include <Arduino.h>
    3: #include "driver/i2s.h"
    4: #include "freertos/FreeRTOS.h"
    5: #include "freertos/task.h"
    6: #include "freertos/ringbuf.h"
    7: #include "usb/usb_host.h" 
    8: 
    9: #define I2S_BCLK_PIN    11
   10: #define I2S_LRCK_PIN    12
   11: #define I2S_DOUT_PIN    13
   12: #define VBUS_LOAD_SW_EN 14 
   13: 
   14: static uint32_t current_sample_rate = 48000;
   15: RingbufHandle_t audio_ring_buffer;
   16: const size_t RING_BUFFER_SIZE = 16384; 
   17: 
   18: #define Q15_MAX_GAIN     32768
   19: #define Q15_MUTE_STEP    164   
   20: volatile bool trigger_mute = false;
   21: volatile bool is_muted = false;
   22: static int32_t current_gain_q15 = Q15_MAX_GAIN; 
   23: 
   24: static usb_host_client_handle_t uac_client_hdl;
   25: static usb_device_handle_t uac_device_hdl = NULL; // New: Handle for the opened device
   26: static uint8_t connected_device_addr = 0;
   27: volatile bool device_is_connected = false;
   28: 
   29: void setup_i2s(uint32_t sample_rate) {
   30:     i2s_config_t i2s_config = {
   31:         .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
   32:         .sample_rate = sample_rate,
   33:         .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
   34:         .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
   35:         .communication_format = I2S_COMM_FORMAT_STAND_I2S,
   36:         .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
   37:         .dma_buf_count = 8,
   38:         .dma_buf_len = 512,
   39:         .use_apll = true,
   40:         .tx_desc_auto_clear = true
   41:     };
   42:     i2s_pin_config_t pin_config = {
   43:         .bck_io_num = I2S_BCLK_PIN,
   44:         .ws_io_num = I2S_LRCK_PIN,
   45:         .data_out_num = I2S_DOUT_PIN,
   46:         .data_in_num = I2S_PIN_NO_CHANGE
   47:     };
   48:     i2s_driver_install(I2S_NUM_0, &i2s_config, 0, NULL);
   49:     i2s_set_pin(I2S_NUM_0, &pin_config);
   50: }
   51: 
   52: void audio_playback_task(void *pvParameters) {
   53:     size_t bytes_written;
   54:     while (true) {
   55:         size_t item_size = 0;
   56:         int16_t *audio_data = (int16_t *)xRingbufferReceive(audio_ring_buffer, &item_size, pdMS_TO_TICKS(10));
   57: 
   58:         if (audio_data != NULL) {
   59:             size_t num_samples = item_size / sizeof(int16_t);
   60:             for (size_t i = 0; i < num_samples; i++) {
   61:                 if (trigger_mute && current_gain_q15 > 0) {
   62:                     current_gain_q15 -= Q15_MUTE_STEP;
   63:                     if (current_gain_q15 <= 0) { current_gain_q15 = 0; is_muted = true; }
   64:                 } else if (!trigger_mute && current_gain_q15 < Q15_MAX_GAIN) {
   65:                     current_gain_q15 += Q15_MUTE_STEP;
   66:                     if (current_gain_q15 > Q15_MAX_GAIN) current_gain_q15 = Q15_MAX_GAIN;
   67:                     is_muted = false;
   68:                 }
   69:                 audio_data[i] = (int16_t)(((int32_t)audio_data[i] * current_gain_q15) >> 15);
   70:             }
   71:             i2s_write(I2S_NUM_0, audio_data, item_size, &bytes_written, portMAX_DELAY);
   72:             vRingbufferReturnItem(audio_ring_buffer, (void *)audio_data);
   73:         }
   74:     }
   75: }
   76: 
   77: void client_event_cb(const usb_host_client_event_msg_t *event_msg, void *arg) {
   78:     if (event_msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
   79:         Serial.printf("\n>>> [USB EVENT] Device Attached (Address: %d) <<<\n", event_msg->new_dev.address);
   80:         
   81:         // 1. Open the device
   82:         esp_err_t err = usb_host_device_open(uac_client_hdl, event_msg->new_dev.address, &uac_device_hdl);
   83:         if (err == ESP_OK) {
   84:             connected_device_addr = event_msg->new_dev.address;
   85:             device_is_connected = true;
   86:             
   87:             // 2. Extract the Device Descriptor
   88:             const usb_device_desc_t *dev_desc;
   89:             err = usb_host_get_device_descriptor(uac_device_hdl, &dev_desc);
   90:             if (err == ESP_OK) {
   91:                 Serial.println("--- DEVICE IDENTIFICATION ---");
   92:                 Serial.printf("Vendor ID  (VID): 0x%04X\n", dev_desc->idVendor);
   93:                 Serial.printf("Product ID (PID): 0x%04X\n", dev_desc->idProduct);
   94:                 Serial.printf("USB Version: %x.%02x\n", (dev_desc->bcdUSB >> 8), (dev_desc->bcdUSB & 0xFF));
   95:                 Serial.println("-----------------------------");
   96:             }
   97:         } else {
   98:             Serial.printf("[ERROR] Failed to open device! Error: 0x%X\n", err);
   99:         }
  100:     } 
  101:     else if (event_msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {
  102:         Serial.println("\n>>> [USB EVENT] Device Detached! <<<\n");
  103:         trigger_mute = true; 
  104:         device_is_connected = false;
  105:         connected_device_addr = 0;
  106:         
  107:         // Properly close the device to prevent memory leaks
  108:         if (uac_device_hdl != NULL) {
  109:             usb_host_device_close(uac_client_hdl, uac_device_hdl);
  110:             uac_device_hdl = NULL;
  111:         }
  112:     }
  113: }
  114: 
  115: void usb_host_lib_task(void *arg) {
  116:     while (true) {
  117:         uint32_t event_flags;
  118:         usb_host_lib_handle_events(portMAX_DELAY, &event_flags);
  119:         if (event_flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
  120:             usb_host_device_free_all(); 
  121:         }
  122:     }
  123: }
  124: 
  125: void usb_host_client_task(void *arg) {
  126:     usb_host_client_config_t client_config = {
  127:         .is_synchronous = false,
  128:         .max_num_event_msg = 5,
  129:         .async = {
  130:             .client_event_callback = client_event_cb,
  131:             .callback_arg = NULL
  132:         }
  133:     };
  134:     
  135:     ESP_ERROR_CHECK(usb_host_client_register(&client_config, &uac_client_hdl));
  136:     
  137:     while (true) {
  138:         usb_host_client_handle_events(uac_client_hdl, portMAX_DELAY);
  139:     }
  140: }
  141: 
  142: void setup() {
  143:     Serial.begin(115200);
  144:     delay(2000); 
  145:     
  146:     Serial.println("\n\n========================================");
  147:     Serial.println("====== STARTING USB AUDIO HOST v1.5 ======");
  148:     Serial.println("========================================");
  149: 
  150:     pinMode(VBUS_LOAD_SW_EN, OUTPUT);
  151:     digitalWrite(VBUS_LOAD_SW_EN, LOW); 
  152:     delay(50);
  153:     digitalWrite(VBUS_LOAD_SW_EN, HIGH); 
  154: 
  155:     setup_i2s(current_sample_rate);
  156:     audio_ring_buffer = xRingbufferCreate(RING_BUFFER_SIZE, RINGBUF_TYPE_BYTEBUF);
  157: 
  158:     usb_host_config_t host_config = {
  159:         .skip_phy_setup = false,
  160:         .intr_flags = ESP_INTR_FLAG_LEVEL1,
  161:     };
  162:     
  163:     ESP_ERROR_CHECK(usb_host_install(&host_config));
  164: 
  165:     xTaskCreatePinnedToCore(audio_playback_task, "Audio_Out", 4096, NULL, 5, NULL, 1);
  166:     xTaskCreatePinnedToCore(usb_host_lib_task, "USB_Lib_Task", 4096, NULL, 4, NULL, 0);
  167:     xTaskCreatePinnedToCore(usb_host_client_task, "USB_Client_Task", 4096, NULL, 3, NULL, 0);
  168: }
  169: 
  170: void loop() { 
  171:     Serial.println("[HEARTBEAT] System is running...");
  172:     delay(1000); 
  173: }
```

