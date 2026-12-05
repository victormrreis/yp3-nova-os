/* NOVA OS AG7 device port — Smartlink SL6801 (MP3 GENAI).
 *
 * Architecture:
 * - PreTask (task 11) runs switch_page. At 0x00D0DD34 (bl page24_init), the Gate
 *   intercepts the call and branches to nova_entry().
 * - nova_entry() executes on PreTask: calls sl_page24_init() to ensure stock
 *   IPC / ring buffer / queue messages are formatted and dispatched to ViewTask,
 *   pauses stock GUI refresh, registers st.pump if needed, arms NOVA_PENDING_START,
 *   and returns cleanly to switch_page (lr = 0x00D0DD38).
 * - ViewTask (task 3) executes pump() via stock lv_timer_handler (0x00D590B4).
 *   ViewTask single-owns all LVGL calls, UI rendering, keypad events, and teardown.
 * - On exit, nova_lifecycle_teardown() unpauses stock GUI, invalidates the screen,
 *   and calls sl_page_back() to return cleanly to Home (page 1).
 */
#include "lvgl.h"
#include "ui/nova_ui.h"
#include <string.h>
#include <stdint.h>

#ifdef NOVA_PORT_HOST_TEST
extern volatile uint8_t nova_host_lcd_busy;
extern volatile uint8_t nova_host_key_mailbox;
extern volatile uint8_t nova_host_view_active;
extern int nova_host_start_result;
#define NOVA_NOINIT
#define NOVA_LCD_BUSY (&nova_host_lcd_busy)
#define NOVA_KEY_MAILBOX (&nova_host_key_mailbox)
#define NOVA_VIEW_ACTIVE (&nova_host_view_active)
#define NOVA_BUSY_TIMEOUT 3u
#define NOVA_ENTRY_SECTION
#else
#define NOVA_NOINIT __attribute__((section(".noinit")))
#define NOVA_LCD_BUSY ((volatile uint8_t *)0x0081D46Au)
#define NOVA_KEY_MAILBOX ((volatile uint8_t *)0x00823D7Cu)
#define NOVA_VIEW_ACTIVE ((volatile uint8_t *)0x0081BC6Cu)
#define NOVA_BUSY_TIMEOUT 500000u
#define NOVA_ENTRY_SECTION __attribute__((section(".text.nova_entry")))
#endif

/* Stock LCD device: flush path used by the stock LVGL flush_cb (0x811674) */
typedef struct {
	uint8_t cmd;            /* 4 = write window */
	uint8_t pad0;
	uint16_t x, y, pad1, w, h;
	uint8_t pad2[5];
	uint8_t flag;           /* 1 = skip rev16 in driver (we use LV_COLOR_16_SWAP 1) */
	uint8_t pad3[6];
} sl_lcd_req_t;
extern void sl_lcd_write(void *dev, const void *pixels, uint32_t zero, sl_lcd_req_t *req);
extern void *sl_lcd_dev;                 /* RAM 0x81D3B4: opened "/dev/lcd" */

/* Stock keypad read_cb (0xD21110): raw key events -> LVGL keys */
extern void sl_key_read(lv_indev_drv_t *drv, lv_indev_data_t *data);

/* Stock LVGL objects, paused while NOVA owns the screen */
extern uint8_t *sl_disp_def;             /* 0x81D198: stock lv_disp_t*, refr_timer at +4 */
extern uint8_t sl_indev_drv[];           /* 0x81CDF8: stock lv_indev_drv_t, read_timer at +20 */
#define LV_TIMER_PAUSED_OFS 20           /* stock lv_timer_create writes paused=0 at +20 */

/* ROM heap and FatFs (FSIZE_t is 64-bit: f_lseek takes the offset in r2:r3) */
extern void *sl_malloc(uint32_t n);
extern void sl_free(void *p);
extern uint32_t sl_heap_free(void);
extern int sl_f_open(void *fp, const char *path, uint8_t mode);
extern int sl_f_lseek(void *fp, uint64_t ofs);
extern int sl_f_read(void *fp, void *buf, uint32_t n, uint32_t *br);
extern int sl_f_close(void *fp);
extern int sl_printf(const char *fmt, ...);

/* Stock GUI loop hooks */
extern void *sl_lv_timer_create(void (*cb)(void *timer), uint32_t period, void *user_data); /* 0xD59020 */
extern void sl_page24_init(uint32_t from_page, uint32_t arg1, uint32_t ctrl_id);           /* 0xD04324 */
extern void sl_page_back(uint32_t from_page, uint32_t arg1, uint32_t ctrl_id);             /* 0xD0E138 */

/* Dispatcher loads base 0x00823D05: offset +10 = active/old page, offset +11 = new page */
extern volatile uint8_t sl_page_state[];
#define RECORDER_PAGE 24
#define STOCK_PAGE_ACTIVE (sl_page_state[10] == 24 || sl_page_state[11] == 24)

/* Stock lv_disp_t invalidation layout */
#define DISP_INV_AREAS 48
#define DISP_INV_JOINED 304
#define DISP_INV_P 336

extern volatile uint32_t sl_dwt_cyccnt, sl_dwt_ctrl;
#define CPU_HZ 192000000u
#define FIL_BYTES 4608

static uint32_t last_cyc, ms_acc;
static void *heap_blocks[3];   /* ROM-heap blocks released on exit */
static void nova_exit(void);

/* Diagnostic ring buffer in .noinit (256 bytes) */
typedef struct {
	uint32_t ts;
	uint8_t event;
	uint8_t d0;
	uint8_t d1;
	uint8_t d2;
} nova_diag_entry_t;

static struct {
	uint32_t head;
	uint32_t pump_count;
	nova_diag_entry_t entries[30];
} diag_buf NOVA_NOINIT;

static inline void diag_log(uint8_t ev, uint8_t d0, uint8_t d1, uint8_t d2) {
	uint32_t idx = diag_buf.head % 30;
	diag_buf.entries[idx].ts = sl_dwt_cyccnt;
	diag_buf.entries[idx].event = ev;
	diag_buf.entries[idx].d0 = d0;
	diag_buf.entries[idx].d1 = d1;
	diag_buf.entries[idx].d2 = d2;
	diag_buf.head++;
}

static void flush_cb(lv_disp_drv_t *drv, const lv_area_t *a, lv_color_t *px) {
	sl_lcd_req_t r;
	memset(&r, 0, sizeof r);
	r.cmd = 4;
	r.x = (uint16_t)a->x1;
	r.y = (uint16_t)a->y1;
	r.w = (uint16_t)(a->x2 - a->x1 + 1);
	r.h = (uint16_t)(a->y2 - a->y1 + 1);
	r.flag = 1; /* Pre-swapped RGB565 via LV_COLOR_16_SWAP 1, driver skips rev16 */
	if (sl_lcd_dev) {
		sl_lcd_write(sl_lcd_dev, px, 0, &r);
		/* Wait for LCD SPI/DMA hardware transfer to finish before releasing buffer */
		volatile uint8_t *lcd_busy = NOVA_LCD_BUSY;
		uint32_t timeout = NOVA_BUSY_TIMEOUT;
		while (*lcd_busy && --timeout) {
			__asm volatile("nop");
		}
		if (*lcd_busy) {
			/* Timeout: DMA hardware is still accessing px.
			 * Never authorize buffer reuse while DMA can access it! */
			diag_log(0x3E, 0, 0, *lcd_busy);
			return;
		}
	}
	lv_disp_flush_ready(drv);
}

/* Keypad read callback: read raw hardware key, translate to NOVA/LVGL key */
static void keypad_read(lv_indev_drv_t *drv, lv_indev_data_t *d) {
	d->key = 0;
	d->state = LV_INDEV_STATE_RELEASED;
	sl_key_read(drv, d);
	if (d->key) {
		diag_log(0x14, (uint8_t)d->key, (uint8_t)d->state, *(volatile uint8_t *)0x00823D7Au);
	}
	d->key = nova_key_translate_stock(d->key, &d->state);
}

static void tick(void) {
	uint32_t c = sl_dwt_cyccnt;
	ms_acc += c - last_cyc;
	last_cyc = c;
	if (ms_acc >= CPU_HZ / 1000) {
		lv_tick_inc(ms_acc / (CPU_HZ / 1000));
		ms_acc %= CPU_HZ / 1000;
	}
}

/* Stock in-flight observation points */
#define stock_handler_running   (*(volatile const uint8_t *)0x00823E9Du != 0)
#define stock_timer_iterating   (*(void *volatile const *)0x0081D2D0u != NULL)

static inline void dmb(void) {
#ifdef NOVA_PORT_HOST_TEST
	__asm volatile("" ::: "memory");
#else
	__asm volatile("dmb ish" ::: "memory");
#endif
}

/* NOVA lifecycle states */
enum {
	NOVA_OFF           = 0,   /* stock owns the screen */
	NOVA_PENDING_START = 1,   /* PreTask asked to enter; ViewTask will start */
	NOVA_ACTIVE        = 2,   /* ViewTask owns LVGL and pumps the UI */
	NOVA_PENDING_EXIT  = 3,   /* exit requested; ViewTask will tear down */
	NOVA_PARKED        = 4,   /* torn down; idling */
};

/* Survives crt_init (.noinit) */
static struct {
	uint32_t magic;
	void *pump;             /* stock lv_timer driving NOVA */
	volatile uint8_t state; /* NOVA_* lifecycle state */
	uint8_t reentry;        /* ViewTask-only reentry guard */
} st NOVA_NOINIT;
#define ST_MAGIC 0x4E4F5641u

static void stock_gui_pause(int pause) {
	uint8_t *t;
	if (sl_disp_def && (t = *(uint8_t **)(sl_disp_def + 4)))
		t[LV_TIMER_PAUSED_OFS] = (uint8_t)(pause ? (t[LV_TIMER_PAUSED_OFS] | 1) : (t[LV_TIMER_PAUSED_OFS] & ~1));
}

/* Mark the whole stock screen dirty so its next refresh repaints over NOVA's frame */
static void stock_invalidate_all(void) {
	uint8_t *d = sl_disp_def;
	lv_area_t full = { 0, 0, NOVA_W - 1, NOVA_H - 1 };
	if (!d) return;
	memcpy(d + DISP_INV_AREAS, &full, sizeof full);
	d[DISP_INV_JOINED] = 0;
	*(uint32_t *)(d + DISP_INV_P) = (*(uint32_t *)(d + DISP_INV_P) & ~0x3FFu) | 1;
}

/* ---- native playback through the stock MediaTask (task 8) ---- */
typedef struct {
	uint8_t mode, pad[3];
	uint32_t index;          /* mode 0: db_audio.db record number */
	uint32_t arg1, arg2;     /* seek: arg1 = seconds, arg2 = 1 (SPKPLAY 0xD41E2A) */
} sl_media_req_t;
extern void sl_media_cmd(sl_media_req_t *req, uint32_t cmd);   /* 0xCFEBC8 */
extern void sl_music_set_mode(uint32_t mode);                  /* 0xCFF260 */
extern void sl_music_set_index(uint32_t index);                /* 0xCFF23C */
extern uint8_t *sl_media_info(void);                           /* 0xD40B58: decoder info, +12 = duration s */
extern volatile uint8_t sl_media[];                            /* 0x81CF4C: +0 state, +4 handle, +24 track index */
extern volatile uint8_t sl_music[];                            /* 0x81BC84: +0 mode, +32 index */
enum { MC_PLAY = 0, MC_STOP = 1, MC_PAUSE = 2, MC_RESUME = 3, MC_SEEK = 10 };
enum { MS_IDLE = 0, MS_SPKPLAY = 2, MS_BTREADY = 16, MS_BTPLAY = 17 };

static uint16_t cur_track = 0xFFFF;

static void media(uint32_t cmd, uint32_t arg1) {
	sl_media_req_t r;
	memset(&r, 0, sizeof r);
	r.mode = 0;
	r.index = cur_track;
	r.arg1 = arg1;
	if (cmd == MC_SEEK) r.arg2 = 1;
	sl_media_cmd(&r, cmd);
}

static int au_open_track(void *u, uint16_t track, uint32_t *dur_ms) {
	(void)u;
	cur_track = track;
	sl_music_set_mode(0);          /* list "all music": index == db_audio record */
	sl_music_set_index(track);
	media(MC_PLAY, 0);
	*dur_ms = 0;                   /* known once decoder runs (au_duration) */
	return 0;
}

static void au_run(void *u, int playing) {
	(void)u;
	media(playing ? MC_RESUME : MC_PAUSE, 0);
}

static int playing_state(void) {
	uint8_t s = sl_media[0];
	return s == MS_SPKPLAY || s == MS_BTPLAY;
}

static uint32_t au_duration(void *u) {
	uint8_t *info;
	(void)u;
	if (!playing_state() || !(info = sl_media_info())) return 0;
	return *(volatile uint32_t *)(info + 12) * 1000u;
}

static uint32_t au_position(void *u) {
	uint32_t dur = au_duration(u);
	uint8_t *info;
	if (!dur) return 0;
	if (*(volatile uint32_t *)(sl_music + 32) != cur_track) return dur;
	info = sl_media_info();
	return info ? *(volatile uint32_t *)(info + 52) : 0;
}

static void au_seek(void *u, uint32_t ms) {
	(void)u;
	media(MC_SEEK, ms / 1000u);
}

static void au_close(void *u) {
	(void)u;
}

/* ---- volume: stock per-output levels 0..100 at 0x81BC30 (+44 wired, +48 BT, +56 phone) ---- */
extern uint32_t sl_vol_type(void);            /* 0xCFC5C4: 2 = BT, 3 = phone, else wired */
extern uint32_t sl_vol_level(uint32_t type);  /* 0xCFC5A8 */
extern int sl_vol_nv_save(void);              /* 0xCFE79C: NV record 26, all four levels */
extern volatile uint8_t sl_vol[];             /* 0x81BC30 */
#define MC_VOLUME 11
static uint32_t vol_save_at;                  /* tick when debounced NV write is due */

static int volume_get(void) {
	return (int)sl_vol_level(sl_vol_type());
}

static void volume_set(int percent) {
	uint32_t type = sl_vol_type(), lvl = (uint32_t)(percent < 0 ? 0 : percent > 100 ? 100 : percent);
	unsigned ofs = type == 2 ? 48 : type == 3 ? 56 : 44;
	*(volatile uint32_t *)(sl_vol + ofs) = lvl;
	{
		sl_media_req_t r;
		memset(&r, 0, sizeof r);
		r.index = cur_track;
		r.arg2 = type << 16 | lvl;
		sl_media_cmd(&r, MC_VOLUME);
	}
	vol_save_at = lv_tick_get() + 2000;
}

static void volume_flush(int force) {
	if (vol_save_at && (force || (int32_t)(lv_tick_get() - vol_save_at) >= 0)) {
		vol_save_at = 0;
		sl_vol_nv_save();
	}
}

static const nova_audio_t stock_audio = {
	NULL, NULL, au_run, au_position, au_seek, au_close, au_open_track, au_duration,
};

/* ---- Bluetooth: stock A2DP-source control ---- */
extern void sl_bt_open(uint32_t mode);      /* 0xD923BC */
extern void sl_bt_close(void);              /* 0xD923E4 */
extern void sl_bt_inquiry_start(void);      /* 0xD92408 */
extern void sl_bt_inquiry_stop(void);       /* 0xD92428 */
extern void sl_bt_connect(void *addr);      /* 0xD9247C */
extern void sl_bt_disconnect(void *addr);   /* 0xD924B0 */
extern void sl_bt_unpair(void *addr);       /* 0xD92448 */
extern volatile uint8_t sl_bt_mgr[];        /* 0x81BC0C */
#define BT_ENTRY 80
#define BT_SLOTS 30

static int bt_power_on;

static uint8_t *bt_list_base(int paired) {
	return *(uint8_t **)(sl_bt_mgr + (paired ? 12 : 8));
}

static int bt_enabled(void *c) {
	return bt_power_on || sl_media[0] == MS_BTREADY || sl_media[0] == MS_BTPLAY;
}

static void bt_set_enabled(void *c, int on) {
	bt_power_on = on != 0;
	if (on) sl_bt_open(2);
	else sl_bt_close();
}

static int bt_routing(void *c) {
	return sl_media[0] == MS_BTPLAY || sl_media[0] == MS_BTREADY;
}

static int bt_fill(void *c, int paired, nova_bt_dev_t *out, int cap) {
	int list_id = paired ? 1 : 0;
	uint8_t *base = bt_list_base(paired);
	int n = 0;
	bt_snap_cnt[list_id] = 0;
	if (paired) bt_conn_valid = 0;
	if (!base || !out || cap <= 0) return 0;
	for (int i = 0; i < BT_SLOTS && n < cap; i++) {
		uint8_t *e = base + i * BT_ENTRY;
		int empty = 1;
		for (int b = 4; b < 10; b++) if (e[b]) { empty = 0; break; }
		if (empty) continue;
		out[n].state = e[0];
		memcpy(out[n].bdaddr, e + 4, 6);
		memcpy(bt_snap_addr[list_id][n], e + 4, 6);
		if (e[0] == NOVA_BT_CONNECTED) {
			memcpy(bt_conn_addr, e + 4, 6);
			bt_conn_valid = 1;
		}
		out[n].cod = *(uint32_t *)(e + 12);
		{
			int k = 0;
			while (k < NOVA_BT_NAME - 1 && e[16 + k]) { out[n].name[k] = (char)e[16 + k]; k++; }
			out[n].name[k] = 0;
		}
		n++;
	}
	bt_snap_cnt[list_id] = n;
	return n;
}

static void bt_inquiry(void *c, int start_scan) {
	if (start_scan) sl_bt_inquiry_start();
	else sl_bt_inquiry_stop();
}

static void bt_connect(void *c, int paired, int idx) {
	int list_id = paired ? 1 : 0;
	if (bt_list_base(paired) && idx >= 0 && idx < bt_snap_cnt[list_id])
		sl_bt_connect(bt_snap_addr[list_id][idx]);
}

static void bt_disconnect(void *c) {
	if (bt_conn_valid) sl_bt_disconnect(bt_conn_addr);
}

static void bt_forget(void *c, int idx) {
	if (bt_list_base(1) && idx >= 0 && idx < bt_snap_cnt[1])
		sl_bt_unpair(bt_snap_addr[1][idx]);
}

/* ---- favorites + equalizer ---- */
extern void sl_like_refresh(void);   /* 0xCFF0A8 */
extern void sl_like_toggle(void);    /* 0xCFF354 */
#define MC_EQMODE 8
#define PLAYER_LIKE 20

static int fav_get(void) {
	sl_like_refresh();
	return sl_music[PLAYER_LIKE] & 1;
}

static void fav_toggle(void) {
	sl_like_toggle();
}

static void eq_set(int preset) {
	sl_media_req_t r;
	memset(&r, 0, sizeof r);
	r.index = cur_track;
	r.arg2 = (uint32_t)(preset < 0 ? 0 : preset > 6 ? 6 : preset);
	sl_media_cmd(&r, MC_EQMODE);
}

static const nova_bt_t stock_bt = {
	NULL, bt_enabled, bt_set_enabled, bt_routing, bt_fill, bt_inquiry, bt_connect, bt_disconnect, bt_forget,
};

/* ---- DBROOT streaming ---- */
static void *fil;
static uint32_t fil_pos = 0xFFFFFFFFu;

static int db_read(void *u, uint32_t off, void *buf, uint32_t len) {
	uint32_t br = 0;
	(void)u;
	if (off != fil_pos && sl_f_lseek(fil, off)) return -1;
	fil_pos = 0xFFFFFFFFu;
	if (sl_f_read(fil, buf, len, &br) || br != len) return -1;
	fil_pos = off + len;
	return 0;
}

static uint16_t db_count(void) {
	uint8_t b[1];
	uint32_t lo = 0, hi = 0xFFFE;
	while (lo < hi) {
		uint32_t mid = (lo + hi + 1) / 2;
		if (db_read(NULL, mid * 542u - 1, b, 1) == 0) lo = mid;
		else hi = mid - 1;
	}
	return (uint16_t)lo;
}

static nova_lib_t lib;
static nova_player_t player;

static void lib_open(void) {
	static uint16_t no_queue[1];
	static nova_track_t no_order[1];
	static uint8_t empty_storage[NOVA_LIB_CACHE * 542 + 16];
	uint16_t n = 0;
	void *storage = NULL, *scratch = NULL, *queue = NULL, *order = NULL;
	fil = sl_malloc(FIL_BYTES);
	if (fil) {
		memset(fil, 0, FIL_BYTES);
		if (sl_f_open(fil, "0:\\DBROOT\\db_audio.db", 1) == 0) {
			n = db_count();
		} else {
			sl_free(fil);
			fil = NULL;
		}
	}
	sl_printf("nova: %u tracks, heap free %u\n", n, sl_heap_free());
	if (n && sl_heap_free() > nova_lib_stream_storage_size(n) + 4u * n + 4u * n + 8192u) {
		storage = sl_malloc(nova_lib_stream_storage_size(n));
		scratch = sl_malloc(4u * n);
		queue = sl_malloc(2u * n);
		order = sl_malloc(2u * n);
	}
	if (storage && scratch && queue && order &&
			nova_lib_build_stream(&lib, n, db_read, NULL, storage, nova_lib_stream_storage_size(n), scratch, 4u * n) == 0) {
		sl_free(scratch);
		heap_blocks[0] = storage;
		heap_blocks[1] = queue;
		heap_blocks[2] = order;
		nova_player_init(&player, &lib, &stock_audio, queue, order);
		return;
	}
	if (storage) sl_free(storage);
	if (scratch) sl_free(scratch);
	if (queue) sl_free(queue);
	if (order) sl_free(order);
	if (fil) {
		sl_f_close(fil);
		sl_free(fil);
		fil = NULL;
	}
	sl_printf("nova: library unavailable, running empty\n");
	nova_lib_build(&lib, (const uint8_t *)"", 0, empty_storage, sizeof empty_storage);
	nova_player_init(&player, &lib, NULL, no_queue, no_order);
}

#define DB_REC 542
#define DB_PATH_LEN 255
static int fav_list(uint16_t *out, int cap) {
	enum { LIKE_REC = 510, LIKE_GROUP_RECS = 1024 };
	void *lf;
	uint8_t *rec, *libr;
	int k = 0;
	if (!out || cap <= 0) return 0;
	lf = sl_malloc(FIL_BYTES);
	rec = sl_malloc(LIKE_REC);
	libr = sl_malloc(DB_REC);
	if (!lf || !rec || !libr) { if (lf) sl_free(lf); if (rec) sl_free(rec); if (libr) sl_free(libr); return 0; }
	memset(lf, 0, FIL_BYTES);
	if (sl_f_open(lf, "0:\\DBROOT\\db_like.db", 1) == 0) {
		for (int i = 0; i < LIKE_GROUP_RECS && k < cap; i++) {
			uint32_t br = 0;
			const uint8_t *rec_end;
			size_t len;
			if (sl_f_lseek(lf, (uint64_t)(uint32_t)i * LIKE_REC) || sl_f_read(lf, rec, LIKE_REC, &br) || br != LIKE_REC) break;
			if (rec[0] == 0) break;
			rec_end = memchr(rec, 0, DB_PATH_LEN);
			if (!rec_end) continue;
			len = (size_t)(rec_end - rec);
			for (uint16_t t = 0; t < lib.track_count; t++) {
				const uint8_t *lib_end;
				if (db_read(NULL, (uint32_t)t * DB_REC, libr, DB_REC)) break;
				lib_end = memchr(libr, 0, DB_PATH_LEN);
				if (lib_end && (size_t)(lib_end - libr) == len && memcmp(libr, rec, len) == 0) { out[k++] = t; break; }
			}
		}
		sl_f_close(lf);
	}
	fil_pos = 0xFFFFFFFFu;
	sl_free(lf); sl_free(rec); sl_free(libr);
	return k;
}

static uint32_t clk_base = 12 * 60, clk_tick;
static int sw_clock_minutes(void) {
	return (int)((clk_base + (lv_tick_get() - clk_tick) / 60000u) % 1440u);
}
static void sw_clock_set(int m) {
	clk_base = (uint32_t)(((m % 1440) + 1440) % 1440);
	clk_tick = lv_tick_get();
}

/* Runs ONLY on ViewTask (from nova_lifecycle_startup inside pump) */
static int start(void) {
#ifdef NOVA_PORT_HOST_TEST
	return nova_host_start_result;
#else
	static lv_disp_draw_buf_t buf;
	static lv_color_t b1[NOVA_W * 20];
	static lv_disp_drv_t disp;
	static lv_indev_drv_t kp;
	lv_indev_t *indev;
	nova_app_t app = { 0 };

	/* Discard any pending keystroke in mailbox from previous screens */
	*(volatile uint8_t *)0x00823D7Cu = 0;

	stock_gui_pause(1);
	sl_dwt_ctrl |= 1;
	last_cyc = sl_dwt_cyccnt;

	lv_init();
	lv_disp_draw_buf_init(&buf, b1, NULL, NOVA_W * 20);
	lv_disp_drv_init(&disp);
	disp.hor_res = NOVA_W;   /* 128 */
	disp.ver_res = NOVA_H;   /* 160 */
	disp.flush_cb = flush_cb;
	disp.draw_buf = &buf;
	if (!lv_disp_drv_register(&disp)) {
		lv_deinit();
		stock_invalidate_all();
		stock_gui_pause(0);
		return -1;
	}
	lv_indev_drv_init(&kp);
	kp.type = LV_INDEV_TYPE_KEYPAD;
	kp.read_cb = keypad_read;
	indev = lv_indev_drv_register(&kp);
	if (!indev) {
		lv_deinit();
		stock_invalidate_all();
		stock_gui_pause(0);
		return -1;
	}
	lv_group_set_default(lv_group_create());
	lv_indev_set_group(indev, lv_group_get_default());
	lib_open();
	app.lib = &lib;
	app.player = &player;
	app.volume = volume_get();
	app.set_volume = volume_set;
	app.exit_request = nova_exit;
	clk_tick = lv_tick_get();
	app.clock_minutes = sw_clock_minutes;
	app.clock_set = sw_clock_set;
	app.bt = &stock_bt;
	app.fav_get = fav_get;
	app.fav_toggle = fav_toggle;
	app.eq_set = eq_set;
	app.fav_list = fav_list;

	nova_ui_init(&app);

	/* Force immediate first frame render to LCD! */
	lv_refr_now(NULL);

	return 0;
#endif
}

extern uint32_t _sidata[], _sdata[], _edata[], _sbss[], _ebss[];

static void crt_init(void) {
#ifndef NOVA_PORT_HOST_TEST
	memcpy(_sdata, _sidata, (size_t)((char *)_edata - (char *)_sdata));
	memset(_sbss, 0, (size_t)((char *)_ebss - (char *)_sbss));
#endif
}

static void nova_exit(void) {
	diag_log(0x20, 0, 0, 0);
	if (st.state == NOVA_ACTIVE) st.state = NOVA_PENDING_EXIT;
}

static void nova_lifecycle_teardown(void) {
	volume_flush(1);
	if (fil) sl_f_close(fil);
	for (unsigned i = 0; i < 3; i++) {
		if (heap_blocks[i]) {
			sl_free(heap_blocks[i]);
			heap_blocks[i] = NULL;
		}
	}
	if (fil) {
		sl_free(fil);
		fil = NULL;
	}
	stock_invalidate_all();
	stock_gui_pause(0);

	/* Return to stock Home (page 1) */
	sl_page_back(24, 0, 0);

	st.state = NOVA_PARKED;
	diag_log(0x21, (uint8_t)sl_page_state[10], (uint8_t)sl_page_state[11], 0);
}

static void nova_lifecycle_startup(void) {
	diag_log(0x11, (uint8_t)sl_page_state[10], (uint8_t)sl_page_state[11], 0);
	if (!STOCK_PAGE_ACTIVE) {
		st.state = NOVA_OFF;
		return;
	}
	crt_init();
	if (start() == 0) {
		st.state = NOVA_ACTIVE;
		diag_log(0x12, 0, 0, 0);
	} else {
		st.state = NOVA_PARKED;
		diag_log(0x13, 0, 0, 0);
	}
}

static void pump(void *timer) {
	(void)timer;
	if (st.reentry) return;
	st.reentry = 1;

	diag_log(0x10, st.state, (uint8_t)sl_page_state[10], (uint8_t)sl_page_state[0x68]);

	switch (st.state) {
	case NOVA_PENDING_START:
		nova_lifecycle_startup();
		break;
	case NOVA_PENDING_EXIT:
		nova_lifecycle_teardown();
		break;
	case NOVA_PARKED:
		if (!STOCK_PAGE_ACTIVE) st.state = NOVA_OFF;
		break;
	case NOVA_ACTIVE:
		if (!STOCK_PAGE_ACTIVE) {
			nova_lifecycle_teardown();
			break;
		}
		/* Assert ViewTask active flag so ViewTask continuously loops,
		 * runs lv_timer_handler, and legitimately feeds Task 3 watchdog at 0x00CF82A4 */
		*NOVA_VIEW_ACTIVE |= 1;

		diag_buf.pump_count++;
		tick();
		lv_timer_handler();
		nova_ui_process();
		if (st.state == NOVA_ACTIVE) volume_flush(0);
		break;
	default:
		break;
	}
	st.reentry = 0;
}

/* Intercepts "bl page24_init" at 0x00D0DD34 in switch_page (PreTask).
 * Must be at entry point 0x00DA4001 (.text.nova_entry). */
void NOVA_ENTRY_SECTION nova_entry(uint32_t from_page, uint32_t arg1, uint32_t ctrl_id) {
	diag_log(0x01, (uint8_t)from_page, (uint8_t)arg1, (uint8_t)ctrl_id);

	/* 1. Wake ViewTask first so sl_page24_init IPC helpers (0x00D0D818, 0x00D0D880)
	 * successfully post handshake messages to Task 2 (MainTask) and ViewTask */
	*NOVA_VIEW_ACTIVE |= 1;
	sl_page24_init(from_page, arg1, ctrl_id);
	diag_log(0x02, (uint8_t)sl_page_state[10], (uint8_t)sl_page_state[11], (uint8_t)sl_page_state[0x68]);

	/* Discard any residual keystroke in mailbox from before page switch */
	*NOVA_KEY_MAILBOX = 0;

	/* 2. Validate .noinit against this boot */
#ifdef NOVA_PORT_HOST_TEST
#define NOVA_IN_SRAM(p) (1)
#else
#define NOVA_IN_SRAM(p) ((uintptr_t)(p) >= 0x00800000u && (uintptr_t)(p) < 0x00880000u)
#endif
	if (st.magic != ST_MAGIC || st.state > NOVA_PARKED ||
	    (st.pump && (!NOVA_IN_SRAM(st.pump) ||
	                 *(void **)((uint8_t *)st.pump + 8) != (void *)pump))) {
		memset(&st, 0, sizeof st);
		st.magic = ST_MAGIC;
		st.state = NOVA_OFF;
	}

	/* 3. Pause stock GUI so stock Voice Recorder is not refreshed by ViewTask */
	stock_gui_pause(1);

	/* 4. One-time pump timer creation in stock _lv_timer_ll */
	if (!st.pump) {
		st.pump = sl_lv_timer_create(pump, 20, NULL);
		dmb();
		if (!st.pump) {
			stock_gui_pause(0);
			return;
		}
		diag_log(0x03, 0, 0, 0);
	}

	st.state = NOVA_PENDING_START;
	dmb();
}
