#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zmk/endpoints.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/ble.h>
#include <zmk/hog.h>
#include <zmk/usb.h>

LOG_MODULE_REGISTER(corne_diag, LOG_LEVEL_WRN);

static atomic_t local_events, remote_events, reports, errors, ble_reports, ble_errors;
static uint32_t reset_flags;
static int reset_status;

int __real_zmk_usb_hid_send_keyboard_report(void);
int __wrap_zmk_usb_hid_send_keyboard_report(void) {
    int rc = __real_zmk_usb_hid_send_keyboard_report();
    atomic_inc(rc ? &errors : &reports);
    return rc;
}

int __real_zmk_hog_send_keyboard_report(struct zmk_hid_keyboard_report_body *body);
int __wrap_zmk_hog_send_keyboard_report(struct zmk_hid_keyboard_report_body *body) {
    int rc = __real_zmk_hog_send_keyboard_report(body);
    atomic_inc(rc ? &ble_errors : &ble_reports);
    return rc;
}

static int count_input(const zmk_event_t *ev) {
    const struct zmk_position_state_changed *e = as_zmk_position_state_changed(ev);
    if (e) {
        atomic_inc(e->source == ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL ? &local_events : &remote_events);
    }
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(corne_diag, count_input);
ZMK_SUBSCRIPTION(corne_diag, zmk_position_state_changed);

static void heartbeat(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(corne_tick, heartbeat);
static void prefer_usb(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(corne_prefer_usb, prefer_usb);
static void prefer_usb(struct k_work *work) {
    int result = zmk_endpoints_select_transport(ZMK_TRANSPORT_USB);
    LOG_WRN("CORNE prefer_usb result=%d", result);
}
static void heartbeat(struct k_work *work) {
    LOG_WRN("CORNE ms=%u reset_rc=%d flags=0x%x ready=%d usb=%d ble=%d local=%d remote=%d sent=%d errors=%d ble_sent=%d ble_errors=%d",
            k_uptime_get_32(), reset_status, reset_flags, zmk_usb_is_hid_ready(),
            zmk_endpoints_selected().transport == ZMK_TRANSPORT_USB, zmk_ble_active_profile_is_connected(),
            (int)atomic_get(&local_events), (int)atomic_get(&remote_events),
            (int)atomic_get(&reports), (int)atomic_get(&errors),
            (int)atomic_get(&ble_reports), (int)atomic_get(&ble_errors));
    k_work_reschedule(&corne_tick, K_SECONDS(2));
}

static int diag_start(void) {
    reset_status = hwinfo_get_reset_cause(&reset_flags);
    k_work_schedule(&corne_tick, K_SECONDS(2));
    k_work_schedule(&corne_prefer_usb, K_SECONDS(5));
    return 0;
}
SYS_INIT(diag_start, APPLICATION, 95);
