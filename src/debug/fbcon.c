/********************************************************************************
 * Text console on the linear framebuffer that GRUB hands over.
 *
 * GRUB switches to a graphics mode before it starts the kernel, so the VGA text
 * buffer at 0xb8000 is not visible.  This console draws the debug output into
 * the framebuffer instead.  It is needed on machines without a serial port.
 *
 * Text is kept in memory and only changed cells are drawn: reading from or
 * rewriting all of an uncached framebuffer is very slow on real hardware.
 * While the window manager owns the screen the text is recorded but not drawn,
 * so that a panic can show the messages that led to it.
 *******************************************************************************/

#include "all.h"
#include "arch/multiboot.h"
#include "debug/fbcon.h"
#include "debug/fbcon_font.h"

#define FBCON_MAX_COLS 240
#define FBCON_MAX_ROWS 120

static u1_t *fb_base = NULL;	/* NULL: no usable framebuffer */
static int fb_pitch, fb_pixelBytes, fb_height;
static int cols, rows;
static int cur_row, cur_col;
static int visible;

static char text[FBCON_MAX_ROWS][FBCON_MAX_COLS];	/* what should be on the screen */
static char drawn[FBCON_MAX_ROWS][FBCON_MAX_COLS];	/* what is on the screen */

/* White on black only, so the order of the colour components does not matter. */
static void draw_cell(int row, int col)
{
	const u2_t *glyph;
	u1_t *line;
	int ch = text[row][col];
	int x, y;

	if (ch < FONT_FIRST || ch > FONT_LAST)
		ch = ' ';
	glyph = fbcon_font[ch - FONT_FIRST];
	line = fb_base + row * FONT_HEIGHT * fb_pitch + col * FONT_WIDTH * fb_pixelBytes;

	for (y = 0; y < FONT_HEIGHT; y++) {
		for (x = 0; x < FONT_WIDTH; x++) {
			u4_t color = (glyph[y] & (1 << (FONT_WIDTH - 1 - x))) ? 0xffffffff : 0;
			volatile u1_t *pixel = line + x * fb_pixelBytes;

			switch (fb_pixelBytes) {
			case 4:
				*(volatile u4_t *) pixel = color;
				break;
			case 3:
				pixel[0] = pixel[1] = pixel[2] = (u1_t) color;
				break;
			case 2:
				*(volatile u2_t *) pixel = (u2_t) color;
				break;
			}
		}
		line += fb_pitch;
	}
	drawn[row][col] = text[row][col];
}

static void draw_changes(void)
{
	int r, c;

	for (r = 0; r < rows; r++)
		for (c = 0; c < cols; c++)
			if (text[r][c] != drawn[r][c])
				draw_cell(r, c);
}

/* Move up by a quarter of the screen at a time: one redraw serves many lines. */
static void scroll(void)
{
	int step = rows / 4;
	int r, c;

	for (r = 0; r < rows; r++)
		for (c = 0; c < cols; c++)
			text[r][c] = r + step < rows ? text[r + step][c] : ' ';
	cur_row = rows - step;
	if (visible)
		draw_changes();
}

/* Returns 0 if GRUB did not provide a framebuffer this console can draw on. */
int fbcon_init(void)
{
	struct multiboot_framebuffer *fb = multiboot_get_framebuffer();
	int r, c;

	fb_base = NULL;
	if (fb == NULL || fb->framebuffer_type != 1)	/* 1: direct RGB */
		return 0;
	if (((u8_t) fb->framebuffer_addr >> 32) != 0)	/* not addressable without paging */
		return 0;
	fb_pixelBytes = (fb->framebuffer_bpp + 7) / 8;
	if (fb_pixelBytes < 2 || fb_pixelBytes > 4)
		return 0;

	fb_pitch = fb->framebuffer_pitch;
	fb_height = fb->framebuffer_height;
	cols = fb->framebuffer_width / FONT_WIDTH;
	rows = fb_height / FONT_HEIGHT;
	if (cols > FBCON_MAX_COLS)
		cols = FBCON_MAX_COLS;
	if (rows > FBCON_MAX_ROWS)
		rows = FBCON_MAX_ROWS;
	if (cols < 1 || rows < 4)
		return 0;

	for (r = 0; r < rows; r++)
		for (c = 0; c < cols; c++)
			text[r][c] = ' ';
	cur_row = 0;
	cur_col = 0;
	visible = 0;
	fb_base = (u1_t *) (u4_t) fb->framebuffer_addr;
	fbcon_show();
	return 1;
}

/* Take the screen (back) and draw the recorded text. */
void fbcon_show(void)
{
	u4_t *p, *end;
	int r, c;

	if (fb_base == NULL || visible)
		return;

	end = (u4_t *) (fb_base + fb_height * fb_pitch);
	for (p = (u4_t *) fb_base; p < end; p++)
		*(volatile u4_t *) p = 0;
	for (r = 0; r < rows; r++)
		for (c = 0; c < cols; c++)
			drawn[r][c] = ' ';
	visible = 1;
	draw_changes();
}

/* A graphics driver has set another mode. It owns the screen, so nothing is drawn now. */
void fbcon_set_mode(u4_t base, int width, int height, int pitch, int bitsPerPixel)
{
	int pixelBytes = (bitsPerPixel + 7) / 8;

	visible = 0;
	if (pixelBytes < 2 || pixelBytes > 4 || width < FONT_WIDTH || height < 4 * FONT_HEIGHT) {
		fb_base = NULL;
		return;
	}
	fb_pixelBytes = pixelBytes;
	fb_pitch = pitch;
	fb_height = height;
	/* cells never used before are 0, which draw_cell() takes for a space */
	cols = width / FONT_WIDTH;
	rows = height / FONT_HEIGHT;
	if (cols > FBCON_MAX_COLS)
		cols = FBCON_MAX_COLS;
	if (rows > FBCON_MAX_ROWS)
		rows = FBCON_MAX_ROWS;
	if (cur_col >= cols)
		cur_col = 0;
	if (cur_row >= rows)
		cur_row = rows - 1;
	fb_base = (u1_t *) base;
}

/* Leave the screen to its new owner, but keep recording. */
void fbcon_hide(void)
{
	visible = 0;
}

static void put_cell(int ch)
{
	int row = cur_row, col = cur_col;

	/* Several CPUs may print at once, so do not trust the cursor. */
	if (row < 0 || row >= rows || col < 0 || col >= cols)
		return;
	text[row][col] = ch;
	if (visible && drawn[row][col] != ch)
		draw_cell(row, col);
}

void fbcon_putc(int ch)
{
	if (fb_base == NULL)
		return;

	switch (ch) {
	case '\n':
		cur_col = 0;
		cur_row++;
		break;
	case '\r':
		cur_col = 0;
		break;
	case '\b':
		if (cur_col > 0)
			cur_col--;
		break;
	case '\t':
		cur_col = (cur_col + 8) & ~7;
		break;
	default:
		if (ch < FONT_FIRST || ch > FONT_LAST)
			return;
		put_cell(ch);
		cur_col++;
		break;
	}

	if (cur_col >= cols) {
		cur_col = 0;
		cur_row++;
	}
	if (cur_row >= rows)
		scroll();
}
