#include <stdlib.h>

#include <bsp/board_api.h>
#include <hardware/i2c.h>
#include <pico/stdio.h>
#include <tusb.h>

#include <QuadratureDecoder.h>

#include "config_button.h"
#include "hid.h"
#include "led.h"
#include "mcp.h"
#include "usb/usb_descriptors.h"


#define MCP_INPUT_ADDR         0x20
#define MCP_OUTPUT_ADDR        0x27
#define MCP_INPUT_IRQ_PIN 6

#define QUAD_ENC_BASE 2 // also does 3

#define I2C_GPIO_PIN_SDA 4
#define I2C_GPIO_PIN_SCL 5


void hid_task(bool dirty, hid_button_report_t* report);
static void send_hid_report(uint8_t report_id, hid_button_report_t* report);


static led_state_t led_state = BLINK_NOT_MOUNTED;
static hid_incoming_data_t hid_incoming_data;

MCPInput mcp_button0(i2c0, MCP_INPUT_ADDR, MCP_INPUT_IRQ_PIN);
MCPOutput mcp_output0(i2c0, MCP_OUTPUT_ADDR);
static Input* inputs[] = {
    &mcp_button0,
};


static Config* config[] = {
    new ConfigButton(&mcp_button0, 6, 6),
    new ConfigButton(&mcp_button0, 7, 7),
};

int main(void)
{
    // Initialize TinyUSB stack
    board_init();
    tusb_init();


    i2c_init(i2c0, 400000);
    gpio_set_function(I2C_GPIO_PIN_SDA, GPIO_FUNC_I2C);
    gpio_set_function(I2C_GPIO_PIN_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(I2C_GPIO_PIN_SDA);
    gpio_pull_up(I2C_GPIO_PIN_SCL);

    int err = 0;
    for (size_t i = 0; i < TU_ARRAY_SIZE(inputs); ++i) {
        err |= inputs[i]->init();
    }
    err |= mcp_output0.init();
    err |= led_init();

    for (size_t i = 0; i < TU_ARRAY_SIZE(config); ++i) {
        Config* c = config[i];
        if ((err = c->init()) != 0) {
            sleep_ms(1000);
            printf("init failed for config %d bad: %d\n", i, err);
            err = 1;
        }
    }
    QuadratureDecoder decoder;
    int32_t lastCounter0 = 0;
    int32_t lastCounter1 = 0;

    decoder.init(pio0);
    int32_t index0 = decoder.addQuadratureEncoder(QUAD_ENC_BASE);
    int32_t index1 = decoder.addQuadratureEncoder(26);

    // TinyUSB board init callback after init
    if (board_init_after_tusb) {
        board_init_after_tusb();
    }

    // let pico sdk use the first cdc interface for std io
    stdio_init_all();

    tud_task();


    if (err != 0) {
        while (true) {
            tud_task();
            led_error();
            printf("failed to init\n");
        }
    }

    printf("hello running\n");
    hid_button_report_t hid_report;
    bool dirty = false;

    // main run loop
    absolute_time_t nextSampleTime = get_absolute_time();
    while (1) {
        // TinyUSB device task | must be called regurlarly
        tud_task();
        dirty = false;

        for (size_t i = 0; i < TU_ARRAY_SIZE(inputs); ++i) {
            if(inputs[i]->changed()) {
                for (size_t j = 0; j < TU_ARRAY_SIZE(config); ++j) {
                    if(config[j]->hardware_data_source == inputs[i]) {
                        dirty |= config[j]->process(&hid_report, &hid_incoming_data);
                    }
                }
            }
        }
        if(mcp_button0.changed()) {
            uint16_t button_state = mcp_button0.read();
            mcp_output0.write(button_state);
        }

        if (time_reached(nextSampleTime)) {
            nextSampleTime = make_timeout_time_ms(100);
            int32_t currCounter0 = decoder.getCount(index0);
            int32_t deltaCounter0 = currCounter0 - lastCounter0;
            lastCounter0 = currCounter0;
            int32_t currCounter1 = decoder.getCount(index1);
            int32_t deltaCounter1 = currCounter1 - lastCounter1;
            lastCounter1 = currCounter1;
            printf("curr0: %ld, delta0: %ld; curr1: %ld, delta1: %ld\n", currCounter0, deltaCounter0, currCounter1, deltaCounter1);
        }


        hid_task(dirty, &hid_report);

        led_task(led_state);
        sleep_us(0); // make printing work?
    }

    // indicate no error
    return 0;
}

//--------------------------------------------------------------------+
// Device callbacks
//--------------------------------------------------------------------+

// Invoked when device is mounted
void tud_mount_cb(void)
{
    led_state = BLINK_MOUNTED;
}

// Invoked when device is unmounted
void tud_umount_cb(void)
{
    led_state = BLINK_NOT_MOUNTED;
}

// Invoked when usb bus is suspended
// remote_wakeup_en : if host allow us  to perform remote wakeup
// Within 7ms, device must draw an average of current less than 2.5 mA from bus
void tud_suspend_cb(bool remote_wakeup_en)
{
    (void)remote_wakeup_en;
    led_state = BLINK_SUSPENDED;
}

// Invoked when usb bus is resumed
void tud_resume_cb(void)
{
    led_state = tud_mounted() ? BLINK_MOUNTED : BLINK_NOT_MOUNTED;
}

//--------------------------------------------------------------------+
// USB HID
//--------------------------------------------------------------------+
// Every 10ms, we will sent 1 report for each HID profile (keyboard, mouse etc ..)
// tud_hid_report_complete_cb() is used to send the next report after previous one is complete
void hid_task(bool dirty, hid_button_report_t* report)
{
    // Poll every 10ms
    static absolute_time_t nextReport = get_absolute_time();

    if (!dirty && ! time_reached(nextReport)) {
        return; // not enough time
    }
    nextReport = make_timeout_time_ms(10);

    // Remote wakeup
    if (tud_suspended() && report->buttons) {
        // Wake up host if we are in suspend mode
        // and REMOTE_WAKEUP feature is enabled by host
        tud_remote_wakeup();
    } else {
        // Send the 1st of report chain, the rest will be sent by tud_hid_report_complete_cb()
        send_hid_report(REPORT_ID_GAMEPAD, report);
    }
}

// Invoked when sent REPORT successfully to host
// Application can use this to send the next report
// Note: For composite reports, report[0] is report ID
void tud_hid_report_complete_cb(uint8_t instance, uint8_t const* report, uint16_t len)
{
    (void)instance;
    (void)len;

    uint8_t next_report_id = report[0] + 1u;

    if (next_report_id < REPORT_ID_COUNT) {
        //send_hid_report(next_report_id, btn);
    }
}

// Invoked when received GET_REPORT control request
// Application must fill buffer report's content and return its length.
// Return zero will cause the stack to STALL request
uint16_t tud_hid_get_report_cb(uint8_t instance,
                               uint8_t report_id,
                               hid_report_type_t report_type,
                               uint8_t* buffer,
                               uint16_t reqlen)
{
    // TODO not Implemented
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)reqlen;

    return 0;
}

// Invoked when received SET_REPORT control request or
// received data on OUT endpoint ( Report ID = 0, Type = 0 )
void tud_hid_set_report_cb(uint8_t instance,
                           uint8_t report_id,
                           hid_report_type_t report_type,
                           uint8_t const* buffer,
                           uint16_t bufsize)
{
    (void)instance;

    if (report_type == HID_REPORT_TYPE_OUTPUT) {
        // Set keyboard LED e.g Capslock, Numlock etc...
        if (report_id == REPORT_ID_GAMEPAD) {
            // bufsize should be (at least) 1
            if (bufsize != sizeof(hid_incoming_data_t)) {
                printf("got a weird size data from hid, report id %d, expected %d bytes, got %d\n",
                       report_id,
                       sizeof(hid_incoming_data_t),
                       bufsize);
                return;
            }

            hid_incoming_data = *(hid_incoming_data_t*)buffer;

            printf("got data\n");
        } else {
            printf("got unexpected output report for id %d", report_id);
        }
    }
}

static void send_hid_report(uint8_t report_id, hid_button_report_t* report)
{
    // skip if hid is not ready yet
    if (!tud_hid_ready())
        return;

    switch (report_id) {
        case REPORT_ID_GAMEPAD: {
            // use to avoid send multiple consecutive zero report for keyboard
            static bool last_report_had_buttons = false;

            if (report->buttons) {
                tud_hid_report(REPORT_ID_GAMEPAD, report, sizeof(*report));

                last_report_had_buttons = true;
            } else if (last_report_had_buttons) {
                tud_hid_report(REPORT_ID_GAMEPAD, report, sizeof(*report));
                last_report_had_buttons = false;
            }
        } break;

        default:
            break;
    }
}

//--------------------------------------------------------------------+
// USB CDC
//--------------------------------------------------------------------+

// callback when data is received on a CDC interface
void tud_cdc_rx_cb(uint8_t itf)
{
    // allocate buffer for the data in the stack
    uint8_t buf[CFG_TUD_CDC_RX_BUFSIZE];

    printf("RX CDC %d\n", itf);

    // read the available data
    // | IMPORTANT: also do this for CDC0 because otherwise
    // | you won't be able to print anymore to CDC0
    // | next time this function is called
    uint32_t count = tud_cdc_n_read(itf, buf, sizeof(buf)-1);

    // check if the data was received on the second cdc interface
    if (itf == 1) {
        // process the received data
        buf[count] = 0; // null-terminate the string
        // now echo data back to the console on CDC 0
        printf("Received on CDC 1: %s\n", buf);

        // and echo back OK on CDC 1
        tud_cdc_n_write(itf, (uint8_t const*)"OK\r\n", 4);
        tud_cdc_n_write_flush(itf);
    }
}
