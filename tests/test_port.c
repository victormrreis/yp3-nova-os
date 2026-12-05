#include "nova_test.h"
#include <stdint.h>
#include <stdlib.h>

#define NOVA_PORT_HOST_TEST
#include "../src/platform/sl6801/port.c"

volatile uint8_t nova_host_lcd_busy;
volatile uint8_t nova_host_key_mailbox;
volatile uint8_t nova_host_view_active;
int nova_host_start_result;

void *sl_lcd_dev;
volatile uint32_t sl_dwt_cyccnt, sl_dwt_ctrl;
volatile uint8_t sl_page_state[256];
uint8_t *sl_disp_def;
volatile uint8_t sl_media[64], sl_music[64], sl_vol[128], sl_bt_mgr[64];
uint8_t sl_indev_drv[64];

static uint8_t timer_storage[32];
static int flush_ready_calls, lcd_write_calls, page_back_calls;

void sl_lcd_write(void *dev, const void *pixels, uint32_t zero, sl_lcd_req_t *req) {
	(void)dev; (void)pixels; (void)zero; (void)req;
	lcd_write_calls++;
}
void lv_disp_flush_ready(lv_disp_drv_t *drv) { (void)drv; flush_ready_calls++; }
void sl_page24_init(uint32_t from, uint32_t arg1, uint32_t ctrl) {
	(void)from; (void)arg1; (void)ctrl;
	sl_page_state[10] = RECORDER_PAGE;
}
void sl_page_back(uint32_t from, uint32_t arg1, uint32_t ctrl) {
	(void)from; (void)arg1; (void)ctrl; page_back_calls++;
}
void *sl_lv_timer_create(void (*cb)(void *), uint32_t period, void *user) {
	(void)period; (void)user;
	*(void **)(timer_storage + 8) = (void *)cb;
	return timer_storage;
}
void sl_free(void *p) { (void)p; }
int sl_f_close(void *p) { (void)p; return 0; }
int sl_vol_nv_save(void) { return 0; }
uint32_t lv_tick_get(void) { return 0; }
void lv_tick_inc(uint32_t ms) { (void)ms; }
uint32_t lv_timer_handler(void) { return 0; }
void nova_ui_process(void) {}

static void reset_port(void) {
	memset(&st, 0, sizeof st);
	memset(&diag_buf, 0, sizeof diag_buf);
	memset((void *)sl_page_state, 0, sizeof sl_page_state);
	memset(timer_storage, 0, sizeof timer_storage);
	nova_host_lcd_busy = 0;
	nova_host_key_mailbox = 0x55;
	nova_host_view_active = 0;
	nova_host_start_result = 0;
	sl_lcd_dev = NULL;
	flush_ready_calls = lcd_write_calls = page_back_calls = 0;
}

static void test_lifecycle(void) {
	reset_port();
	nova_entry(1, 2, 3);
	CHECK_EQ(st.magic, ST_MAGIC);
	CHECK_EQ(st.state, NOVA_PENDING_START);
	CHECK(st.pump == timer_storage);
	CHECK_EQ(nova_host_key_mailbox, 0);
	CHECK_EQ(nova_host_view_active, 1);

	pump(NULL);
	CHECK_EQ(st.state, NOVA_ACTIVE);
	nova_exit();
	CHECK_EQ(st.state, NOVA_PENDING_EXIT);
	pump(NULL);
	CHECK_EQ(st.state, NOVA_PARKED);
	CHECK_EQ(page_back_calls, 1);
	sl_page_state[10] = 0;
	sl_page_state[11] = 0;
	pump(NULL);
	CHECK_EQ(st.state, NOVA_OFF);
}

static void test_noinit_revalidation(void) {
	reset_port();
	st.magic = ST_MAGIC;
	st.state = 99;
	st.pump = (void *)1;
	nova_entry(0, 0, 0);
	CHECK_EQ(st.magic, ST_MAGIC);
	CHECK_EQ(st.state, NOVA_PENDING_START);
	CHECK(st.pump == timer_storage);
}

static void test_flush_busy_handling(void) {
	lv_disp_drv_t drv;
	lv_area_t area = { 1, 2, 3, 4 };
	lv_color_t pixels[6];
	reset_port();
	sl_lcd_dev = (void *)1;
	flush_cb(&drv, &area, pixels);
	CHECK_EQ(lcd_write_calls, 1);
	CHECK_EQ(flush_ready_calls, 1);

	nova_host_lcd_busy = 1;
	flush_cb(&drv, &area, pixels);
	CHECK_EQ(lcd_write_calls, 2);
	CHECK_EQ(flush_ready_calls, 1);
	CHECK_EQ(diag_buf.entries[(diag_buf.head - 1) % 30].event, 0x3E);
}

int main(void) {
	RUN(test_lifecycle);
	RUN(test_noinit_revalidation);
	RUN(test_flush_busy_handling);
	return nova_test_report();
}
