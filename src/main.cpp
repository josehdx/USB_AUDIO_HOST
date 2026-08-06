/* v1.5 - USB Device Opening & Descriptor Extraction */
#include <Arduino.h>
#include "driver/i2s.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/ringbuf.h"
#include "usb/usb_host.h" 

#define I2S_BCLK_PIN    11
#define I2S_LRCK_PIN    12
#define I2S_DOUT_PIN    13
#define VBUS_LOAD_SW_EN 14 

static uint32_t current_sample_rate = 48000;
RingbufHandle_t audio_ring_buffer;
const size_t RING_BUFFER_SIZE = 16384; 

#define Q15_MAX_GAIN     32768
#define Q15_MUTE_STEP    164   
volatile bool trigger_mute = false;
volatile bool is_muted = false;
static int32_t current_gain_q15 = Q15_MAX_GAIN; 

static usb_host_client_handle_t uac_client_hdl;
static usb_device_handle_t uac_device_hdl = NULL; // New: Handle for the opened device
static uint8_t connected_device_addr = 0;
volatile bool device_is_connected = false;

void setup_i2s(uint32_t sample_rate) {
    i2s_config_t i2s_config = {
        .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
        .sample_rate = sample_rate,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 8,
        .dma_buf_len = 512,
        .use_apll = true,
        .tx_desc_auto_clear = true
    };
    i2s_pin_config_t pin_config = {
        .bck_io_num = I2S_BCLK_PIN,
        .ws_io_num = I2S_LRCK_PIN,
        .data_out_num = I2S_DOUT_PIN,
        .data_in_num = I2S_PIN_NO_CHANGE
    };
    i2s_driver_install(I2S_NUM_0, &i2s_config, 0, NULL);
    i2s_set_pin(I2S_NUM_0, &pin_config);
}

void audio_playback_task(void *pvParameters) {
    size_t bytes_written;
    while (true) {
        size_t item_size = 0;
        int16_t *audio_data = (int16_t *)xRingbufferReceive(audio_ring_buffer, &item_size, pdMS_TO_TICKS(10));

        if (audio_data != NULL) {
            size_t num_samples = item_size / sizeof(int16_t);
            for (size_t i = 0; i < num_samples; i++) {
                if (trigger_mute && current_gain_q15 > 0) {
                    current_gain_q15 -= Q15_MUTE_STEP;
                    if (current_gain_q15 <= 0) { current_gain_q15 = 0; is_muted = true; }
                } else if (!trigger_mute && current_gain_q15 < Q15_MAX_GAIN) {
                    current_gain_q15 += Q15_MUTE_STEP;
                    if (current_gain_q15 > Q15_MAX_GAIN) current_gain_q15 = Q15_MAX_GAIN;
                    is_muted = false;
                }
                audio_data[i] = (int16_t)(((int32_t)audio_data[i] * current_gain_q15) >> 15);
            }
            i2s_write(I2S_NUM_0, audio_data, item_size, &bytes_written, portMAX_DELAY);
            vRingbufferReturnItem(audio_ring_buffer, (void *)audio_data);
        }
    }
}

void client_event_cb(const usb_host_client_event_msg_t *event_msg, void *arg) {
    if (event_msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
        Serial.printf("\n>>> [USB EVENT] Device Attached (Address: %d) <<<\n", event_msg->new_dev.address);
        
        // 1. Open the device
        esp_err_t err = usb_host_device_open(uac_client_hdl, event_msg->new_dev.address, &uac_device_hdl);
        if (err == ESP_OK) {
            connected_device_addr = event_msg->new_dev.address;
            device_is_connected = true;
            
            // 2. Extract the Device Descriptor
            const usb_device_desc_t *dev_desc;
            err = usb_host_get_device_descriptor(uac_device_hdl, &dev_desc);
            if (err == ESP_OK) {
                Serial.println("--- DEVICE IDENTIFICATION ---");
                Serial.printf("Vendor ID  (VID): 0x%04X\n", dev_desc->idVendor);
                Serial.printf("Product ID (PID): 0x%04X\n", dev_desc->idProduct);
                Serial.printf("USB Version: %x.%02x\n", (dev_desc->bcdUSB >> 8), (dev_desc->bcdUSB & 0xFF));
                Serial.println("-----------------------------");
            }
        } else {
            Serial.printf("[ERROR] Failed to open device! Error: 0x%X\n", err);
        }
    } 
    else if (event_msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {
        Serial.println("\n>>> [USB EVENT] Device Detached! <<<\n");
        trigger_mute = true; 
        device_is_connected = false;
        connected_device_addr = 0;
        
        // Properly close the device to prevent memory leaks
        if (uac_device_hdl != NULL) {
            usb_host_device_close(uac_client_hdl, uac_device_hdl);
            uac_device_hdl = NULL;
        }
    }
}

void usb_host_lib_task(void *arg) {
    while (true) {
        uint32_t event_flags;
        usb_host_lib_handle_events(portMAX_DELAY, &event_flags);
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            usb_host_device_free_all(); 
        }
    }
}

void usb_host_client_task(void *arg) {
    usb_host_client_config_t client_config = {
        .is_synchronous = false,
        .max_num_event_msg = 5,
        .async = {
            .client_event_callback = client_event_cb,
            .callback_arg = NULL
        }
    };
    
    ESP_ERROR_CHECK(usb_host_client_register(&client_config, &uac_client_hdl));
    
    while (true) {
        usb_host_client_handle_events(uac_client_hdl, portMAX_DELAY);
    }
}

void setup() {
    Serial.begin(115200);
    delay(2000); 
    
    Serial.println("\n\n========================================");
    Serial.println("====== STARTING USB AUDIO HOST v1.5 ======");
    Serial.println("========================================");

    pinMode(VBUS_LOAD_SW_EN, OUTPUT);
    digitalWrite(VBUS_LOAD_SW_EN, LOW); 
    delay(50);
    digitalWrite(VBUS_LOAD_SW_EN, HIGH); 

    setup_i2s(current_sample_rate);
    audio_ring_buffer = xRingbufferCreate(RING_BUFFER_SIZE, RINGBUF_TYPE_BYTEBUF);

    usb_host_config_t host_config = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LEVEL1,
    };
    
    ESP_ERROR_CHECK(usb_host_install(&host_config));

    xTaskCreatePinnedToCore(audio_playback_task, "Audio_Out", 4096, NULL, 5, NULL, 1);
    xTaskCreatePinnedToCore(usb_host_lib_task, "USB_Lib_Task", 4096, NULL, 4, NULL, 0);
    xTaskCreatePinnedToCore(usb_host_client_task, "USB_Client_Task", 4096, NULL, 3, NULL, 0);
}

void loop() { 
    Serial.println("[HEARTBEAT] System is running...");
    delay(1000); 
}