#include "boot_manager.h"

#define BLT_BUFFER_TO_VIDEO 2
#define LOGICAL_WIDTH 1280
#define LOGICAL_HEIGHT 720
#define MAX_FRAMEBUFFER_BYTES (UINT64_C(64) * 1024 * 1024)
#define UI_TEXT_INFORMATION_PAGE_CHARS 64U
#define POINTER_TEXT_NONE ((UINTN)~(UINTN)0)

#define COLOR(r, g, b) { (b), (g), (r), 0 }
static const EFI_GRAPHICS_OUTPUT_BLT_PIXEL color_black = COLOR(0x00,0x00,0x00);
static const EFI_GRAPHICS_OUTPUT_BLT_PIXEL color_surface = COLOR(0x08,0x0B,0x0E);
static const EFI_GRAPHICS_OUTPUT_BLT_PIXEL color_surface2 = COLOR(0x0B,0x12,0x18);
static const EFI_GRAPHICS_OUTPUT_BLT_PIXEL color_cyan = COLOR(0x00,0xB8,0xE6);
static const EFI_GRAPHICS_OUTPUT_BLT_PIXEL color_blue = COLOR(0x39,0x79,0xFF);
static const EFI_GRAPHICS_OUTPUT_BLT_PIXEL color_violet = COLOR(0xAB,0x75,0xFF);
static const EFI_GRAPHICS_OUTPUT_BLT_PIXEL color_green = COLOR(0x00,0xC9,0x6B);
static const EFI_GRAPHICS_OUTPUT_BLT_PIXEL color_yellow = COLOR(0xEA,0xC6,0x38);
static const EFI_GRAPHICS_OUTPUT_BLT_PIXEL color_orange = COLOR(0xFF,0x8B,0x28);
static const EFI_GRAPHICS_OUTPUT_BLT_PIXEL color_red = COLOR(0xF0,0x44,0x55);
static const EFI_GRAPHICS_OUTPUT_BLT_PIXEL color_text = COLOR(0xD7,0xE0,0xE8);
static const EFI_GRAPHICS_OUTPUT_BLT_PIXEL color_dim = COLOR(0xA8,0xB4,0xC0);
static const EFI_GRAPHICS_OUTPUT_BLT_PIXEL color_line = COLOR(0x19,0x35,0x43);

static EFI_GUID graphics_guid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
static EFI_GUID simple_pointer_guid = EFI_SIMPLE_POINTER_PROTOCOL_GUID;
static EFI_GUID absolute_pointer_guid = EFI_ABSOLUTE_POINTER_PROTOCOL_GUID;
static UINT32 scale_q8;
static UINT32 offset_x;
static UINT32 offset_y;
static BOOLEAN draw_ok;
static EFI_GRAPHICS_OUTPUT_BLT_PIXEL *retained_render_buffer;
static UINT64 rendered_countdown_label_key = UINT64_MAX;
static UINT64 rendered_countdown_bar_key = UINT64_MAX;

static void pointer_cursor_restore(BootManager *manager);
static void pointer_cursor_paint(BootManager *manager);
static void pointer_text_cursor_restore(BootManager *manager);
static BOOLEAN pointer_cursor_present(BootManager *manager);
static BOOLEAN pointer_cursor_intersects(BootManager *manager, UINT32 x, UINT32 y,
                                         UINT32 width, UINT32 height);
static UINT32 pointer_surface_width(const BootManager *manager);
static UINT32 pointer_surface_height(const BootManager *manager);
static UINT64 pointer_clamp_q8(UINT64 position, UINT32 dimension);
static void pointer_rebase_to_logical(BootManager *manager);
static void pointer_disable_graphics(BootManager *manager);

enum {
    COUNTDOWN_LABEL_CHANGED = 1U,
    COUNTDOWN_BAR_CHANGED = 2U
};

static void block_rendering_after_release_failure(BootManager *manager,
                                                  EFI_STATUS status) {
    LaunchOperation previous_operation = manager->feedback_operation;
    EFI_STATUS previous_status = manager->feedback_status;
    BOOLEAN previous_status_valid = manager->feedback_status_valid;
    manager->registry.resource_ownership_uncertain = 1;
    manager->registry.automatic_boot = 0;
    manager->registry.auto_boot_blocked = 1;
    manager->registry.force_menu = 1;
    manager->registry.menu_disabled = 0;
    manager->registry.default_available = 0;
    manager->registry.default_index = 0;
    manager->countdown_active = 0;
    manager->remaining_ms = 0;
    pointer_disable_graphics(manager);
    draw_ok = 0;
    ui_set_diagnostic(manager,
        "FRAMEBUFFER OWNERSHIP UNCERTAIN; AUTOMATIC BOOT AND FIRMWARE RETURN BLOCKED",
        LAUNCH_OPERATION_RESOURCE_STATE, status, 1);
    if (previous_status_valid)
        ui_set_diagnostic_secondary(manager, previous_operation, previous_status);
}

static EFI_STATUS release_render_buffer(BootManager *manager) {
    EFI_STATUS status;
    if (manager->render_buffer == 0) {
        if (manager->render_buffer_bytes == 0) return EFI_SUCCESS;
        block_rendering_after_release_failure(manager, EFI_COMPROMISED_DATA);
        return EFI_COMPROMISED_DATA;
    }
    if (retained_render_buffer == manager->render_buffer) {
        block_rendering_after_release_failure(manager, EFI_ACCESS_DENIED);
        manager->render_buffer = 0;
        manager->render_buffer_bytes = 0;
        return EFI_ACCESS_DENIED;
    }
    if (retained_render_buffer != 0) {
        block_rendering_after_release_failure(manager, EFI_OUT_OF_RESOURCES);
        return EFI_OUT_OF_RESOURCES;
    }
    status = manager->system_table->BootServices->FreePool != 0
        ? manager->system_table->BootServices->FreePool(manager->render_buffer)
        : EFI_UNSUPPORTED;
    if (status == EFI_SUCCESS) {
        manager->render_buffer = 0;
        manager->render_buffer_bytes = 0;
        return status;
    }
    retained_render_buffer = manager->render_buffer;
    manager->render_buffer = 0;
    manager->render_buffer_bytes = 0;
    status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    block_rendering_after_release_failure(manager, status);
    return status;
}

static BOOLEAN present_region(BootManager *manager, UINT32 x, UINT32 y,
                              UINT32 width, UINT32 height) {
    EFI_STATUS status;
    UINTN stride;
    if (manager->graphics == 0 || manager->render_buffer == 0 ||
        width == 0 || height == 0 || x >= manager->width || y >= manager->height) return 0;
    if (width > manager->width - x) width = manager->width - x;
    if (height > manager->height - y) height = manager->height - y;
    stride = (UINTN)manager->width * sizeof(EFI_GRAPHICS_OUTPUT_BLT_PIXEL);
    status = manager->graphics->Blt(manager->graphics, manager->render_buffer,
                                    BLT_BUFFER_TO_VIDEO, x, y, x, y,
                                    width, height, stride);
    if (status != EFI_SUCCESS && manager->ui_graphics_status == EFI_SUCCESS)
        manager->ui_graphics_status = status;
    return status == EFI_SUCCESS;
}

static BOOLEAN present_frame(BootManager *manager) {
    return present_region(manager, 0, 0, manager->width, manager->height);
}

/*
 * VesperBoot's source-authored 5x7 glyph set. The seven values for each
 * printable ASCII character are five-bit row masks, high bit at left. This
 * table was drawn for this renderer; no external font asset or font table is
 * used. Keep all 95 printable ASCII slots explicit for predictable fallback
 * rendering of firmware-provided names and diagnostics.
 */
static const UINT8 glyph_rows[95][7] = {
    [' '-32] = {0,0,0,0,0,0,0}, ['!'-32] = {4,4,4,4,0,4,4},
    ['"'-32] = {10,10,0,0,0,0,0}, ['#'-32] = {10,31,10,31,10,0,0},
    ['$'-32] = {4,15,20,14,5,30,4}, ['%'-32] = {24,25,2,4,8,19,3},
    ['&'-32] = {12,18,20,8,21,18,13}, [39-32] = {2,2,4,0,0,0,0},
    ['('-32] = {1,2,4,8,4,2,1}, [')'-32] = {16,8,4,2,4,8,16},
    ['*'-32] = {0,21,14,31,14,21,0}, ['+'-32] = {0,4,4,14,4,4,0},
    [','-32] = {0,0,0,0,4,4,8}, ['-'-32] = {0,0,0,14,0,0,0},
    ['.'-32] = {0,0,0,0,0,4,4}, ['/'-32] = {1,2,4,4,8,16,16},
    ['0'-32] = {14,17,21,21,17,17,14}, ['1'-32] = {12,4,4,4,4,4,14},
    ['2'-32] = {14,17,1,6,8,16,31}, ['3'-32] = {30,1,1,6,1,1,30},
    ['4'-32] = {2,6,10,18,31,2,3}, ['5'-32] = {31,16,16,30,1,1,14},
    ['6'-32] = {6,8,16,30,17,17,14}, ['7'-32] = {31,1,2,4,8,4,4},
    ['8'-32] = {14,17,17,10,17,17,14}, ['9'-32] = {14,17,17,15,1,1,12},
    [':'-32] = {0,10,10,0,10,10,0}, [';'-32] = {0,10,10,0,10,10,4},
    ['<'-32] = {1,2,4,16,4,2,1}, ['='-32] = {0,14,0,14,0,0,0},
    ['>'-32] = {16,8,4,1,4,8,16}, ['?'-32] = {14,17,1,2,4,0,12},
    ['@'-32] = {14,17,23,21,23,16,14},
    ['A'-32] = {4,10,10,17,31,17,17}, ['B'-32] = {28,18,18,28,18,18,28},
    ['C'-32] = {7,8,16,16,16,8,7}, ['D'-32] = {28,18,17,17,17,18,28},
    ['E'-32] = {31,16,16,30,16,16,15}, ['F'-32] = {31,16,16,28,16,16,16},
    ['G'-32] = {7,8,16,19,17,9,7}, ['H'-32] = {17,17,31,17,31,17,17},
    ['I'-32] = {14,4,4,4,4,4,12}, ['J'-32] = {3,1,1,1,17,17,14},
    ['K'-32] = {17,18,20,24,20,18,16}, ['L'-32] = {16,16,16,16,16,16,15},
    ['M'-32] = {17,27,21,17,17,17,17}, ['N'-32] = {17,25,21,19,17,17,15},
    ['O'-32] = {14,17,17,21,17,17,14}, ['P'-32] = {30,17,17,30,16,16,15},
    ['Q'-32] = {14,17,17,17,21,18,12}, ['R'-32] = {30,17,17,30,20,18,16},
    ['S'-32] = {14,16,16,14,2,2,28}, ['T'-32] = {31,4,4,4,4,4,0},
    ['U'-32] = {17,17,17,17,17,17,15}, ['V'-32] = {17,17,17,17,10,10,4},
    ['W'-32] = {17,17,17,21,21,27,17}, ['X'-32] = {17,10,4,4,10,17,17},
    ['Y'-32] = {17,10,4,4,4,4,4}, ['Z'-32] = {31,2,4,8,16,16,31},
    ['['-32] = {12,8,8,8,8,8,12}, ['\\'-32] = {16,8,4,4,2,1,1},
    [']'-32] = {6,2,2,2,2,2,6}, ['^'-32] = {4,10,17,0,0,0,0},
    ['_'-32] = {0,0,0,0,0,31,0}, [96-32] = {8,4,2,0,0,0,0},
    ['a'-32] = {0,0,12,2,14,18,14}, ['b'-32] = {16,16,28,18,18,18,28},
    ['c'-32] = {0,0,7,8,16,8,7}, ['d'-32] = {1,1,14,17,17,17,14},
    ['e'-32] = {0,0,14,17,30,16,14}, ['f'-32] = {6,8,8,28,8,8,8},
    ['g'-32] = {0,0,14,17,19,14,1}, ['h'-32] = {16,16,28,18,18,18,18},
    ['i'-32] = {4,0,12,4,4,4,12}, ['j'-32] = {2,0,6,2,2,18,12},
    ['k'-32] = {16,16,18,20,24,20,17}, ['l'-32] = {12,4,4,4,4,4,12},
    ['m'-32] = {0,0,26,21,21,17,17}, ['n'-32] = {0,0,28,18,18,18,18},
    ['o'-32] = {0,0,14,17,21,17,14}, ['p'-32] = {0,0,28,18,18,28,16},
    ['q'-32] = {0,0,14,17,17,14,1}, ['r'-32] = {0,0,22,24,16,16,16},
    ['s'-32] = {0,0,14,16,12,2,28}, ['t'-32] = {8,8,28,8,8,10,4},
    ['u'-32] = {0,0,18,18,18,22,10}, ['v'-32] = {0,0,17,17,10,10,4},
    ['w'-32] = {0,0,17,17,21,27,17}, ['x'-32] = {0,0,17,10,4,10,16},
    ['y'-32] = {0,0,17,17,17,15,2}, ['z'-32] = {0,0,30,2,4,8,15},
    ['{'-32] = {3,4,4,8,4,4,3}, ['|'-32] = {4,4,4,4,4,4,0},
    ['}'-32] = {24,4,4,2,4,4,24}, ['~'-32] = {0,0,9,22,0,0,0}
};

static UINT8 glyph_row(char c, UINTN row) {
    if (c < 32 || c > 126 || row >= 7) return 0;
    return glyph_rows[(UINT8)c - 32][row];
}

static UINT32 px(UINT32 logical, UINT32 offset) {
    return offset + (UINT32)(((UINT64)logical * scale_q8) >> 8);
}

static UINT32 extent(UINT32 logical) {
    UINT32 value = (UINT32)(((UINT64)logical * scale_q8 + 128) >> 8);
    return value == 0 ? 1 : value;
}

static void pointer_rebase_to_logical(BootManager *manager) {
    UINT64 origin_x, origin_y, maximum_x, maximum_y;
    if (manager == 0 || !manager->pointer_position_valid ||
        !manager->graphics_active || scale_q8 == 0)
        return;
    origin_x = (UINT64)offset_x * 256;
    origin_y = (UINT64)offset_y * 256;
    maximum_x = origin_x + (UINT64)LOGICAL_WIDTH * scale_q8;
    maximum_y = origin_y + (UINT64)LOGICAL_HEIGHT * scale_q8;
    manager->pointer_x_q8 = manager->pointer_x_q8 <= origin_x ? 0
        : manager->pointer_x_q8 >= maximum_x
            ? (UINT64)(LOGICAL_WIDTH - 1) * 256
            : (manager->pointer_x_q8 - origin_x) * 256 / scale_q8;
    manager->pointer_y_q8 = manager->pointer_y_q8 <= origin_y ? 0
        : manager->pointer_y_q8 >= maximum_y
            ? (UINT64)(LOGICAL_HEIGHT - 1) * 256
            : (manager->pointer_y_q8 - origin_y) * 256 / scale_q8;
    manager->pointer_x_q8 = pointer_clamp_q8(manager->pointer_x_q8,
                                               LOGICAL_WIDTH);
    manager->pointer_y_q8 = pointer_clamp_q8(manager->pointer_y_q8,
                                               LOGICAL_HEIGHT);
    manager->pointer_x = (UINT32)(manager->pointer_x_q8 >> 8);
    manager->pointer_y = (UINT32)(manager->pointer_y_q8 >> 8);
}

static void pointer_disable_graphics(BootManager *manager) {
    if (manager == 0) return;
    pointer_rebase_to_logical(manager);
    manager->graphics_active = 0;
}

static BOOLEAN fill_physical(BootManager *manager, UINT32 x, UINT32 y,
                             UINT32 width, UINT32 height,
                             const EFI_GRAPHICS_OUTPUT_BLT_PIXEL *color) {
    if (width == 0 || height == 0 || !draw_ok) return 0;
    if (manager->render_buffer == 0) {
        draw_ok = 0;
        return 0;
    }
    if (x >= manager->width || y >= manager->height) return 1;
    if (width > manager->width - x) width = manager->width - x;
    if (height > manager->height - y) height = manager->height - y;
    for (UINT32 row = 0; row < height; row++) {
        UINTN start = (UINTN)(y + row) * manager->width + x;
        for (UINT32 column = 0; column < width; column++)
            manager->render_buffer[start + column] = *color;
    }
    return 1;
}

static void fill_rect(BootManager *manager, UINT32 x, UINT32 y,
                      UINT32 width, UINT32 height,
                      const EFI_GRAPHICS_OUTPUT_BLT_PIXEL *color) {
    fill_physical(manager, px(x, offset_x), px(y, offset_y),
                  extent(width), extent(height), color);
}

static void line(BootManager *manager, INTN x0, INTN y0, INTN x1, INTN y1,
                 const EFI_GRAPHICS_OUTPUT_BLT_PIXEL *color) {
    INTN dx, sx, dy, sy;
    INTN error;
    INTN min_x, max_x, min_y, max_y;
    UINT32 point_size;
    UINT32 max_physical_x, max_physical_y;
    UINT32 previous_x = 0, previous_y = 0;
    BOOLEAN have_previous = 0;
    if (!draw_ok) return;
    if (manager->render_buffer == 0 || color == 0 ||
        x0 < 0 || x0 >= LOGICAL_WIDTH || x1 < 0 || x1 >= LOGICAL_WIDTH ||
        y0 < 0 || y0 >= LOGICAL_HEIGHT || y1 < 0 || y1 >= LOGICAL_HEIGHT ||
        manager->width == 0 || manager->height == 0) {
        draw_ok = 0;
        return;
    }
    point_size = extent(1);
    dx = x1 >= x0 ? x1 - x0 : x0 - x1;
    sx = x0 < x1 ? 1 : -1;
    dy = y1 >= y0 ? y0 - y1 : y1 - y0;
    sy = y0 < y1 ? 1 : -1;
    error = dx + dy;
    min_x = x0 < x1 ? x0 : x1;
    max_x = x0 > x1 ? x0 : x1;
    min_y = y0 < y1 ? y0 : y1;
    max_y = y0 > y1 ? y0 : y1;
    max_physical_x = px((UINT32)max_x, offset_x);
    max_physical_y = px((UINT32)max_y, offset_y);
    if (px((UINT32)min_x, offset_x) >= manager->width ||
        px((UINT32)min_y, offset_y) >= manager->height ||
        max_physical_x >= manager->width || max_physical_y >= manager->height ||
        point_size > manager->width - max_physical_x ||
        point_size > manager->height - max_physical_y) {
        draw_ok = 0;
        return;
    }
    for (;;) {
        UINT32 physical_x = px((UINT32)x0, offset_x);
        UINT32 physical_y = px((UINT32)y0, offset_y);
        if (!have_previous || physical_x != previous_x || physical_y != previous_y) {
            for (UINT32 row = 0; row < point_size; row++) {
                UINTN start = (UINTN)(physical_y + row) * manager->width + physical_x;
                for (UINT32 column = 0; column < point_size; column++)
                    manager->render_buffer[start + column] = *color;
            }
            previous_x = physical_x;
            previous_y = physical_y;
            have_previous = 1;
        }
        if (x0 == x1 && y0 == y1) break;
        {
            INTN twice = 2 * error;
            if (twice >= dy) { error += dy; x0 += sx; }
            if (twice <= dx) { error += dx; y0 += sy; }
        }
    }
}

static void draw_text(BootManager *manager, UINT32 x, UINT32 y, UINT32 size,
                      const char *text,
                      const EFI_GRAPHICS_OUTPUT_BLT_PIXEL *color,
                      UINT32 max_chars) {
    UINT32 cursor = x;
    for (UINT32 n = 0; text[n] != '\0' && n < max_chars && draw_ok; n++) {
        for (UINTN row = 0; row < 7; row++) {
            UINT8 bits = glyph_row(text[n], row);
            UINTN col = 0;
            while (col < 5) {
                UINTN start;
                while (col < 5 && (bits & (UINT8)(1U << (4U - (UINT32)col))) == 0) col++;
                if (col >= 5) break;
                start = col;
                while (col < 5 && (bits & (UINT8)(1U << (4U - (UINT32)col))) != 0) col++;
                fill_rect(manager,
                          cursor + (UINT32)start * size,
                          y + (UINT32)row * size,
                          (UINT32)(col - start) * size,
                          size, color);
            }
        }
        cursor += 6 * size;
    }
}

static void draw_wrapped_text(BootManager *manager, UINT32 x, UINT32 y, UINT32 size,
                              const char *text,
                              const EFI_GRAPHICS_OUTPUT_BLT_PIXEL *color,
                              UINT32 line_capacity, UINT32 line_height, UINT32 max_lines) {
    UINTN position = 0;
    if (text == 0 || color == 0 || size == 0 || line_capacity == 0 ||
        max_lines == 0)
        return;
    for (UINT32 line_number = 0; line_number < max_lines && text[position] != '\0'; line_number++) {
        UINTN length = 0;
        UINTN last_space = 0;

        while (length < line_capacity && text[position + length] != '\0') {
            if (text[position + length] == ' ') last_space = length;
            length++;
        }
        if (text[position + length] != '\0' && last_space > 0) length = last_space;
        if (line_number + 1 == max_lines) {
            UINTN next_position = position + length;
            while (text[next_position] == ' ') next_position++;
            if (text[next_position] != '\0') {
                UINTN visible = length;
                UINTN marker_chars = line_capacity < 3 ? line_capacity : 3;
                if (visible > line_capacity - marker_chars)
                    visible = line_capacity - marker_chars;
                draw_text(manager, x, y + line_number * line_height, size,
                          text + position, color, (UINT32)visible);
                draw_text(manager,
                          x + (UINT32)visible * 6U * size,
                          y + line_number * line_height, size, "...", color,
                          (UINT32)marker_chars);
                return;
            }
        }
        draw_text(manager, x, y + line_number * line_height, size,
                  text + position, color, (UINT32)length);
        position += length;
        while (text[position] == ' ') position++;
    }
}

static void draw_octagonal_orbit(BootManager *manager) {
    static const INTN points[9][2] = {
        {-95,0},{-67,-28},{0,-40},{67,-28},{95,0},{67,28},{0,40},{-67,28},{-95,0}
    };
    for (UINTN i = 0; i < 8; i++) {
        const EFI_GRAPHICS_OUTPUT_BLT_PIXEL *color = (i == 2 || i == 3) ? &color_violet : &color_cyan;
        line(manager, 1080 + points[i][0], 152 + points[i][1],
             1080 + points[i + 1][0], 152 + points[i + 1][1], color);
    }
    fill_rect(manager, 982, 148, 8, 8, &color_cyan);
    fill_rect(manager, 1170, 148, 8, 8, &color_violet);
    fill_rect(manager, 1076, 108, 8, 8, &color_blue);
}

static void draw_nocturne_mark(BootManager *manager, UINT32 left, UINT32 top, UINT32 scale) {
    UINT32 right = left + 48 * scale;
    UINT32 upper = top;
    UINT32 lower = top + 42 * scale;
    line(manager, left, upper, left, lower, &color_cyan);
    line(manager, left, upper, right, lower, &color_cyan);
    line(manager, right, lower, right, upper, &color_violet);
    line(manager, left + 12 * scale, upper + 2 * scale,
         left + 12 * scale, lower - 4 * scale, &color_blue);
}

static const char *secure_boot_state_name(const FirmwareSecureBootState *state);

static void draw_frame(BootManager *manager) {
    fill_rect(manager, 0, 0, LOGICAL_WIDTH, LOGICAL_HEIGHT, &color_black);
    fill_rect(manager, 32, 28, 1216, 2, &color_line);
    fill_rect(manager, 32, 28, 208, 2, &color_cyan);
    fill_rect(manager, 32, 30, 2, 654, &color_line);
    fill_rect(manager, 32, 684, 1216, 2, &color_line);
    fill_rect(manager, 1246, 28, 2, 656, &color_line);
    fill_rect(manager, 32, 28, 12, 12, &color_cyan);
    fill_rect(manager, 1236, 674, 12, 12, &color_violet);
    draw_nocturne_mark(manager, 58, 54, 1);
    draw_text(manager, 122, 49, 3, "VESPERBOOT", &color_text, 16);
    draw_text(manager, 122, 81, 2, "NOCTURNE BOOT MANAGER", &color_cyan, 30);
    draw_text(manager, 1008, 54, 1, "UEFI APPLICATION", &color_dim, 22);
    draw_octagonal_orbit(manager);
    if (manager->ui_mode == UI_MODE_BOOT_MENU) {
        draw_text(manager, 64, 148, 3, "DISCOVERED BOOT TARGETS", &color_text, 28);
        fill_rect(manager, 64, 180, 690, 1, &color_line);
        draw_text(manager, 64, 192, 1, "UEFI BOOTORDER  /  BLS  /  REMOVABLE MEDIA", &color_dim, 52);
        draw_text(manager, 64, 210, 1, "FIRMWARE SECURE BOOT:", &color_dim, 24);
        draw_text(manager, 214, 210, 1,
                  secure_boot_state_name(&manager->firmware_secure_boot),
                  manager->firmware_secure_boot.inconsistent ? &color_red : &color_cyan, 64);
    } else {
        draw_text(manager, 64, 148, 3, "SYSTEM CONTROLS", &color_text, 30);
        fill_rect(manager, 64, 180, 690, 1, &color_line);
        draw_text(manager, 64, 192, 2, "FIRMWARE-LEVEL POWER OPERATIONS", &color_dim, 46);
        draw_text(manager, 64, 216, 1, "FIRMWARE SECURE BOOT:", &color_dim, 24);
        draw_text(manager, 214, 216, 1,
                  secure_boot_state_name(&manager->firmware_secure_boot),
                  manager->firmware_secure_boot.inconsistent ? &color_red : &color_cyan, 64);
    }
}

static const char *target_source_name(TargetSource source) {
    switch (source) {
    case TARGET_SOURCE_BOOT_ORDER: return "UEFI";
    case TARGET_SOURCE_BLS_TYPE1: return "BLS 1";
    case TARGET_SOURCE_BLS_TYPE2: return "UKI";
    case TARGET_SOURCE_REMOVABLE: return "REMOVABLE";
    case TARGET_SOURCE_VESPER_CONFIG: return "VESPER CONFIG";
    default: return "UNKNOWN";
    }
}

static const char *target_category_name(TargetCategory category) {
    switch (category) {
    case TARGET_CATEGORY_UEFI_OPTION: return "UEFI BOOT OPTION";
    case TARGET_CATEGORY_EFI_APPLICATION: return "EFI APPLICATION";
    case TARGET_CATEGORY_OPERATING_SYSTEM: return "OPERATING SYSTEM";
    case TARGET_CATEGORY_REMOVABLE_APPLICATION: return "REMOVABLE APPLICATION";
    case TARGET_CATEGORY_BOOT_PROFILE: return "BOOT PROFILE";
    case TARGET_CATEGORY_DIAGNOSTIC: return "DIAGNOSTIC UTILITY";
    default: return "UNCLASSIFIED";
    }
}

static const char *target_volume_name(BootVolumeRole role) {
    switch (role) {
    case BOOT_VOLUME_ESP: return "ESP";
    case BOOT_VOLUME_XBOOTLDR: return "XBOOTLDR";
    case BOOT_VOLUME_OTHER: return "OTHER PARTITION";
    case BOOT_VOLUME_UNCLASSIFIED: return "UNCLASSIFIED FILESYSTEM";
    }
    return "UNCLASSIFIED FILESYSTEM";
}

static const char *secure_boot_state_name(const FirmwareSecureBootState *state) {
    if (state == 0 || state->inconsistent)
        return "INCONSISTENT OR UNCERTAIN FIRMWARE VARIABLES";
    if (!state->secure_boot_valid)
        return "FIRMWARE STATE UNAVAILABLE OR INVALID";
    if (state->mode == FIRMWARE_SECURE_BOOT_MODE_SETUP)
        return state->secure_boot != 0
            ? "INCONSISTENT: ACTIVE IN SETUP MODE"
            : "INACTIVE; SETUP MODE";
    if (state->mode == FIRMWARE_SECURE_BOOT_MODE_AUDIT)
        return state->secure_boot != 0
            ? "INCONSISTENT: ACTIVE IN AUDIT MODE"
            : "INACTIVE; AUDIT MODE";
    if (state->mode == FIRMWARE_SECURE_BOOT_MODE_USER)
        return state->secure_boot != 0 ? "ACTIVE; USER MODE" : "INACTIVE; USER MODE";
    if (state->mode == FIRMWARE_SECURE_BOOT_MODE_DEPLOYED)
        return state->secure_boot != 0 ? "ACTIVE; DEPLOYED MODE" : "INACTIVE; DEPLOYED MODE";
    if (!state->setup_mode_valid)
        return state->secure_boot != 0
            ? "ACTIVE; SETUP MODE UNAVAILABLE"
            : "INACTIVE; SETUP MODE UNAVAILABLE";
    if (state->setup_mode != 0)
        return "INACTIVE; SETUP MODE OBSERVED; AUDIT/DEPLOYED UNAVAILABLE";
    return state->secure_boot != 0
        ? "ACTIVE; SETUP MODE=0; OPTIONAL MODES INCOMPLETE"
        : "INACTIVE; SETUP MODE=0; OPTIONAL MODES INCOMPLETE";
}

static const char *launch_operation_name(LaunchOperation operation) {
    switch (operation) {
    case LAUNCH_OPERATION_NONE: return "NONE";
    case LAUNCH_OPERATION_OPEN_VOLUME: return "OPEN EFI VOLUME";
    case LAUNCH_OPERATION_OPEN_TARGET: return "OPEN TARGET FILE";
    case LAUNCH_OPERATION_QUERY_TARGET_INFO: return "QUERY FILE INFO";
    case LAUNCH_OPERATION_READ_TARGET_INFO: return "READ FILE INFO";
    case LAUNCH_OPERATION_ALLOCATE_TARGET_INFO: return "ALLOCATE FILE INFO";
    case LAUNCH_OPERATION_BUILD_DEVICE_PATH: return "BUILD DEVICE PATH";
    case LAUNCH_OPERATION_CLOSE_TARGET: return "CLOSE TARGET FILE/VOLUME";
    case LAUNCH_OPERATION_LOAD_IMAGE: return "LOADIMAGE";
    case LAUNCH_OPERATION_START_IMAGE: return "STARTIMAGE";
    case LAUNCH_OPERATION_PUBLISH_SELECTED: return "PUBLISH SELECTED ENTRY";
    case LAUNCH_OPERATION_PUBLISH_LAST_BOOTED: return "PUBLISH SAVED ENTRY";
    case LAUNCH_OPERATION_CLEAR_BOOT_COUNT_PATH: return "CLEAR STALE BOOT COUNT PATH";
    case LAUNCH_OPERATION_UPDATE_BOOT_COUNTER: return "UPDATE BOOT ATTEMPT COUNTER";
    case LAUNCH_OPERATION_PUBLISH_BOOT_COUNT_PATH: return "PUBLISH BOOT COUNT PATH";
    case LAUNCH_OPERATION_PREPARE_INITRD: return "PREPARE LINUX INITRAMFS";
    case LAUNCH_OPERATION_RANDOM_SEED: return "PREPARE EARLY ENTROPY";
    case LAUNCH_OPERATION_RESOURCE_STATE: return "RESOURCE OWNERSHIP";
    case LAUNCH_OPERATION_FREE_LOAD_OPTIONS: return "FREE LOAD OPTIONS";
    case LAUNCH_OPERATION_FREE_EXIT_DATA: return "FREE EXIT DATA";
    case LAUNCH_OPERATION_CLEANUP_INITRD: return "CLEAN UP LINUX INITRAMFS PROTOCOL";
    case LAUNCH_OPERATION_UNLOAD_IMAGE: return "UNLOADIMAGE";
    case LAUNCH_OPERATION_CHECK_IMAGE_HANDLE: return "CHECK IMAGE HANDLE";
    case LAUNCH_OPERATION_WATCHDOG: return "WATCHDOG";
    case LAUNCH_OPERATION_WAIT_FOR_EVENT: return "WAIT FOR EVENT";
    case LAUNCH_OPERATION_READ_KEY: return "READ KEY";
    case LAUNCH_OPERATION_STALL: return "STALL";
    case LAUNCH_OPERATION_CREATE_EVENT: return "CREATE EVENT";
    case LAUNCH_OPERATION_SET_TIMER: return "SET TIMER";
    case LAUNCH_OPERATION_CLOSE_EVENT: return "CLOSE EVENT";
    case LAUNCH_OPERATION_FREE_TARGET_BUFFER: return "FREE TARGET BUFFER";
    default: return "UEFI OPERATION";
    }
}

static void format_status_hex(char output[19], EFI_STATUS status) {
    static const char hex[] = "0123456789ABCDEF";
    output[0] = '0'; output[1] = 'x';
    for (UINTN digit = 0; digit < 16; digit++)
        output[17 - digit] = hex[(status >> (digit * 4)) & 0xF];
    output[18] = '\0';
}

static void format_enrollment_timeout(char output[48], const BootRegistry *registry) {
    static const char hidden[] = "HIDDEN; Y ALWAYS REQUIRED";
    static const char suffix[] = " SEC; Y ALWAYS REQUIRED";
    char reverse[10];
    UINTN length = 0, position = 0;
    if (registry->secure_boot_enroll_timeout_hidden) {
        for (UINTN i = 0; i < sizeof(hidden); i++) output[i] = hidden[i];
        return;
    }
    UINT32 value = (UINT32)registry->secure_boot_enroll_timeout_sec;
    do {
        reverse[length++] = (char)('0' + (value % 10));
        value /= 10;
    } while (value != 0 && length < sizeof(reverse));
    while (length != 0) output[position++] = reverse[--length];
    for (UINTN i = 0; suffix[i] != '\0' && position + 1 < 48; i++)
        output[position++] = suffix[i];
    output[position] = '\0';
}

static const char *enrollment_readback_state(const SecureBootEnrollResult *result,
                                             UINTN index) {
    if (!result->readback_attempted[index]) return "NOT ATTEMPTED";
    if (result->readback_matches_expected[index]) return "EXPECTED VALUE";
    if (result->readback_matches_previous[index]) return "PREVIOUS VALUE";
    if (result->readback_status[index] == EFI_NOT_FOUND) return "VARIABLE ABSENT";
    if (EFI_ERROR(result->readback_status[index])) return "READBACK FAILED";
    return "INCONSISTENT VALUE";
}

static const char *enrollment_dbx_state(const SecureBootEnrollResult *result) {
    if (result->dbx_changed) return "CHANGED FROM REVIEWED SNAPSHOT";
    if (result->dbx_unchanged_verified) return "READBACK VERIFIED UNCHANGED";
    if (result->dbx_readback_attempted) return "PRESERVATION NOT VERIFIED";
    return "NO POST-WRITE OBSERVATION";
}

static void draw_focus_outline(BootManager *manager, UINT32 x, UINT32 y,
                               UINT32 width, UINT32 height,
                               const EFI_GRAPHICS_OUTPUT_BLT_PIXEL *color) {
    if (width < 2 || height < 2) return;
    fill_rect(manager, x, y, width, 2, color);
    fill_rect(manager, x, y + height - 2, width, 2, color);
    fill_rect(manager, x, y + 2, 2, height - 4, color);
    fill_rect(manager, x + width - 2, y + 2, 2, height - 4, color);
}

static void draw_boot_footer(BootManager *manager) {
    draw_text(manager, 64, 638, 2,
              "UP/DOWN MOVE   ENTER BOOT   R RESCAN   I DETAILS   S CONTROLS   ESC FIRMWARE",
              &color_text, 96);
    if (manager->pointer_hover_action == 6)
        draw_focus_outline(manager, 396, 634, 102, 22, &color_cyan);
    else if (manager->pointer_hover_action == 7)
        draw_focus_outline(manager, 528, 634, 114, 22, &color_cyan);
    else if (manager->pointer_hover_action == 5)
        draw_focus_outline(manager, 672, 634, 126, 22, &color_cyan);
    else if (manager->pointer_hover_action == 8)
        draw_focus_outline(manager, 828, 634, 150, 22, &color_cyan);
}

static void draw_control_row(BootManager *manager, UINTN index) {
    static const char *const controls[] = {
        "RESTART SYSTEM", "SHUT DOWN SYSTEM", "RETURN TO BOOT MENU",
        "SECURE BOOT KEY ENROLLMENT"
    };
    UINT32 y;
    BOOLEAN selected;
    if (index >= sizeof(controls) / sizeof(controls[0])) return;
    y = 244 + (UINT32)index * 72;
    selected = index == manager->system_control_selected;
    fill_rect(manager, 64, y, 690, 58, selected ? &color_surface2 : &color_surface);
    if (selected) {
        fill_rect(manager, 64, y, 4, 58, &color_cyan);
        fill_rect(manager, 68, y, 120, 1, &color_cyan);
        fill_rect(manager, 68, y + 57, 120, 1, &color_cyan);
    } else {
        fill_rect(manager, 64, y + 57, 690, 1, &color_line);
    }
    draw_text(manager, 88, y + 17, 2, selected ? ">" : " ",
              selected ? &color_cyan : &color_dim, 1);
    draw_text(manager, 114, y + 14, 2, controls[index],
              selected ? &color_text : &color_dim, 36);
}

static void draw_boot_target_row(BootManager *manager, UINTN index) {
    UINTN visible_end = manager->view_start + BOOT_VISIBLE_TARGETS;
    UINT32 y;
    BOOLEAN selected;
    const BootTarget *entry;
    UINTN title_length = 0;
    const char *title;
    UINT32 title_limit;
    if (visible_end < manager->view_start || visible_end > manager->registry.count)
        visible_end = manager->registry.count;
    if (index < manager->view_start || index >= visible_end) return;
    y = 236 + (UINT32)(index - manager->view_start) * 56;
    selected = index == manager->selected;
    fill_rect(manager, 64, y, 690, 48, selected ? &color_surface2 : &color_surface);
    if (selected) {
        fill_rect(manager, 64, y, 4, 48, &color_cyan);
        fill_rect(manager, 68, y, 100, 1, &color_cyan);
        fill_rect(manager, 68, y + 47, 100, 1, &color_cyan);
    } else {
        fill_rect(manager, 64, y + 47, 690, 1, &color_line);
    }
    draw_text(manager, 86, y + 14, 1, selected ? ">" : " ",
              selected ? &color_cyan : &color_dim, 1);
    entry = &manager->registry.entries[index];
    title = boot_target_text(entry, entry->title);
    if (title == 0) return;
    title_limit = entry->identity_ambiguous ? 26 : 38;
    while (title_length <= title_limit && title_length < entry->title.length &&
           title[title_length] != '\0')
        title_length++;
    if (title_length > title_limit) {
        UINT32 visible = title_limit - 3;
        draw_text(manager, 110, y + 10, 2, title,
                  selected ? &color_text : &color_dim, visible);
        draw_text(manager, 110 + visible * 12, y + 10, 2, "...",
                  selected ? &color_text : &color_dim, 3);
    } else {
        draw_text(manager, 110, y + 10, 2, title,
                  selected ? &color_text : &color_dim, title_limit);
    }
    if (entry->identity_ambiguous)
        draw_text(manager, 432, y + 17, 1, "AMBIGUOUS", &color_red, 12);
    draw_text(manager, 570, y + 17, 1, target_source_name(entry->source),
              selected ? &color_cyan : &color_dim, 14);
    if (manager->registry.default_available && index == manager->registry.default_index)
        draw_text(manager, 672, y + 17, 1, "DEF", &color_green, 4);
}

static UINTN format_ucs2_name_page(char *output, UINTN capacity,
                                   const CHAR16 *name, UINTN name_length,
                                   UINTN offset, UINTN maximum_units) {
    static const char hex[] = "0123456789ABCDEF";
    UINTN used = 0;
    if (output == 0 || capacity == 0) return 0;
    output[0] = '\0';
    if (name == 0 || offset > name_length) return 0;
    UINTN count = name_length - offset;
    if (count > maximum_units) count = maximum_units;
    for (UINTN i = 0; i < count; i++) {
        UINT16 value = (UINT16)name[offset + i];
        UINTN needed = i == 0 ? 4 : 5;
        if (needed >= capacity - used) break;
        if (i != 0) output[used++] = ' ';
        output[used++] = hex[(value >> 12) & 0xF];
        output[used++] = hex[(value >> 8) & 0xF];
        output[used++] = hex[(value >> 4) & 0xF];
        output[used++] = hex[value & 0xF];
    }
    UINTN ellipsis_units = used == 0 ? 3 : 4;
    if (offset + count < name_length &&
        capacity - used > ellipsis_units) {
        if (used != 0) output[used++] = ' ';
        output[used++] = '.';
        output[used++] = '.';
        output[used++] = '.';
    }
    output[used] = '\0';
    return used;
}

static void draw_entry_list(BootManager *manager) {
    if (manager->ui_mode == UI_MODE_SYSTEM_CONTROLS) {
        for (UINTN i = 0; i < 4; i++) draw_control_row(manager, i);
        return;
    }
    if (manager->ui_mode == UI_MODE_CONFIRM_RESTART ||
        manager->ui_mode == UI_MODE_CONFIRM_SHUTDOWN) {
        BOOLEAN restart = manager->ui_mode == UI_MODE_CONFIRM_RESTART;
        const EFI_GRAPHICS_OUTPUT_BLT_PIXEL *accent = restart ? &color_yellow : &color_orange;
        fill_rect(manager, 64, 244, 690, 260, &color_surface);
        fill_rect(manager, 64, 244, 4, 260, accent);
        fill_rect(manager, 68, 244, 120, 2, accent);
        fill_rect(manager, 68, 502, 120, 2, accent);
        draw_text(manager, 92, 276, 3,
                  restart ? "RESTART THE SYSTEM?" : "SHUT DOWN THE SYSTEM?",
                  accent, 30);
        draw_text(manager, 92, 336, 2, "THIS REQUEST GOES TO UEFI FIRMWARE", &color_text, 44);
        draw_text(manager, 92, 370, 2, "WITHOUT LOADING AN OPERATING SYSTEM", &color_text, 44);
        draw_text(manager, 92, 432, 2, "Y CONFIRM", &color_yellow, 18);
        draw_text(manager, 270, 432, 2, "N OR ESC CANCEL", &color_text, 28);
        if (manager->pointer_hover_action == 1)
            draw_focus_outline(manager, 82, 420, 164, 42, &color_yellow);
        else if (manager->pointer_hover_action == 2)
            draw_focus_outline(manager, 258, 420, 350, 42, &color_cyan);
        return;
    }
    if (manager->ui_mode == UI_MODE_ENROLLMENT_LIST) {
        fill_rect(manager, 64, 244, 690, 260, &color_surface);
        fill_rect(manager, 64, 244, 4, 260, &color_orange);
        draw_text(manager, 88, 262, 2, "KEY-SET DIRECTORIES", &color_cyan, 32);
        draw_text(manager, 88, 298, 1, "SOURCE: MANAGER-ORIGIN FILESYSTEM ONLY", &color_text, 44);
        if (manager->enrollment.key_set_count == 0) {
            draw_text(manager, 88, 366, 1, "NO KEY-SET DIRECTORIES FOUND", &color_orange, 42);
        } else {
            UINTN shown = manager->enrollment.key_set_count < 4
                ? manager->enrollment.key_set_count : 4;
            UINTN first = manager->enrollment.selected_key_set >= shown
                ? manager->enrollment.selected_key_set - shown + 1 : 0;
            if (first + shown > manager->enrollment.key_set_count)
                first = manager->enrollment.key_set_count - shown;
            for (UINTN row = 0; row < shown; row++) {
                UINTN i = first + row;
                UINT32 y = 356 + (UINT32)row * 30;
                BOOLEAN selected = i == manager->enrollment.selected_key_set;
                UINTN name_length = 0;
                const CHAR16 *name = secure_boot_enrollment_key_set_name(
                    &manager->enrollment, i, &name_length);
                char name_preview[32];
                format_ucs2_name_page(name_preview, sizeof(name_preview), name,
                                      name_length, 0, 4);
                draw_text(manager, 88, y, 1, selected ? ">" : " ",
                          selected ? &color_cyan : &color_dim, 2);
                draw_text(manager, 112, y, 1, name_preview,
                          selected ? &color_text : &color_dim, 30);
            }
            draw_text(manager, 88, 478, 1,
                      "UP/DOWN SELECT; LEFT/RIGHT PAGE; ENTER INSPECT",
                      &color_dim, 48);
        }
        draw_text(manager, 88, 494, 1, "DISCOVERY DOES NOT WRITE FIRMWARE VARIABLES", &color_green, 46);
        return;
    }
    if (manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM ||
        manager->ui_mode == UI_MODE_ENROLLMENT_RESULT) {
        BOOLEAN confirming = manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM;
        fill_rect(manager, 64, 244, 690, 276, &color_surface);
        fill_rect(manager, 64, 244, 4, 276, confirming ? &color_orange : &color_cyan);
        draw_text(manager, 88, 262, 2,
                  confirming ? "CONFIRM FIRMWARE TRUST CHANGE" : "ENROLLMENT OUTCOME",
                  confirming ? &color_orange : &color_cyan, 40);
        if (confirming) {
            draw_text(manager, 88, 296, 1, "KEY SET:", &color_dim, 10);
            UINTN name_length = 0;
            const CHAR16 *name = secure_boot_enrollment_key_set_name(
                &manager->enrollment, manager->enrollment.selected_key_set,
                &name_length);
            char name_page[48];
            format_ucs2_name_page(name_page, sizeof(name_page), name,
                name_length, manager->enrollment.selected_name_page_offset,
                SECURE_BOOT_ENROLL_NAME_PAGE_UNITS);
            draw_text(manager, 158, 296, 1, name_page, &color_text, 48);
            draw_text(manager, 88, 314, 1, "SOURCE:", &color_dim, 9);
            draw_text(manager, 158, 314, 1, "MANAGER-ORIGIN FILESYSTEM",
                      &color_blue, 32);
            draw_text(manager, 88, 338, 1, "OBSERVED FIRMWARE:", &color_dim, 20);
            draw_wrapped_text(manager, 220, 338, 1,
                              secure_boot_state_name(&manager->firmware_secure_boot),
                              &color_text, 88, 12, 2);
            draw_text(manager, 88, 362, 1,
                      manager->enrollment.eligible ? "ELIGIBILITY: ELIGIBLE AT REVIEW" :
                                                      "ELIGIBILITY: NOT ELIGIBLE",
                      manager->enrollment.eligible ? &color_green : &color_orange, 46);
            draw_wrapped_text(manager, 88, 376, 1, manager->enrollment.eligibility_text,
                              &color_text, 108, 12, 2);
            draw_text(manager, 88, 398, 1, "REPLACES CURRENT db / KEK / PK CONTENTS",
                      &color_orange, 48);
            draw_text(manager, 88, 416, 1,
                      "dbx IS NOT TARGETED; POST-WRITE READBACK MUST VERIFY IT",
                      &color_text, 60);
            draw_text(manager, 88, 434, 1,
                      "PERSISTENT, NOT TRANSACTIONAL; PK CLOSES SETUP MODE",
                      &color_orange, 58);
            draw_text(manager, 88, 452, 1,
                      manager->registry.secure_boot_enroll_action == SECURE_BOOT_ENROLL_ACTION_SHUTDOWN
                          ? "AFTERWARD: FIRMWARE SHUTDOWN REQUEST"
                          : "AFTERWARD: FIRMWARE COLD REBOOT REQUEST",
                      &color_text, 56);
            draw_text(manager, 88, 470, 1,
                      "RECOVERY MAY REQUIRE OWNER / VENDOR FIRMWARE WORK",
                      &color_orange, 58);
            draw_text(manager, 88, 488, 1,
                      "Y CONFIRM THIS SET; N OR ESC CANCEL WITH NO WRITES",
                      &color_yellow, 58);
            if (manager->pointer_hover_action == 1)
                draw_focus_outline(manager, 80, 478, 276, 28, &color_yellow);
            else if (manager->pointer_hover_action == 2)
                draw_focus_outline(manager, 358, 478, 390, 28, &color_cyan);
        } else {
            const char *outcome = "NO OPERATION";
            switch (manager->enrollment.result.outcome) {
            case SECURE_BOOT_ENROLL_OUTCOME_NO_CHANGE: outcome = "NO PERSISTENT CHANGE OBSERVED"; break;
            case SECURE_BOOT_ENROLL_OUTCOME_COMPLETE: outcome = "VARIABLES VERIFIED; RESET REQUESTED"; break;
            case SECURE_BOOT_ENROLL_OUTCOME_PARTIAL: outcome = "PARTIAL; OWNER RECOVERY REQUIRED"; break;
            case SECURE_BOOT_ENROLL_OUTCOME_UNCERTAIN: outcome = "RESULT UNCERTAIN; BOOT BLOCKED"; break;
            default: break;
            }
            draw_text(manager, 88, 336, 1, outcome,
                      manager->trust_state_changed ? &color_orange : &color_green, 48);
            draw_text(manager, 88, 372, 1, "DBX:", &color_dim, 8);
            draw_text(manager, 130, 372, 1,
                      enrollment_dbx_state(&manager->enrollment.result),
                      manager->enrollment.result.dbx_unchanged_verified
                          ? &color_green : &color_orange, 48);
            draw_text(manager, 88, 398, 1, "DB / KEK / PK STATUS DETAILS AT RIGHT", &color_text, 44);
            draw_text(manager, 88, 406, 1, "NO AUTOMATIC RETRY; REVIEW BEFORE NEXT ACTION", &color_orange, 48);
            draw_text(manager, 88, 462, 1, "ENTER / ESC: RETURN TO FIRMWARE CONTROLS", &color_text, 48);
        }
        return;
    }
    if (manager->ui_mode != UI_MODE_BOOT_MENU) return;
    if (manager->registry.count == 0) {
        fill_rect(manager, 64, 244, 690, 116, &color_surface);
        fill_rect(manager, 64, 244, 3, 116, &color_orange);
        draw_text(manager, 88, 262, 2, "NO SUPPORTED BOOT TARGETS", &color_orange, 36);
        draw_text(manager, 88, 298, 1, "PRESS R TO RESCAN AVAILABLE FILESYSTEMS", &color_text, 46);
        draw_text(manager, 88, 322, 1, "BLS TYPE 1 ENTRIES NEEDING DEVICE-TREE OPERATIONS ARE REJECTED", &color_dim, 62);
        return;
    }
    UINTN end = manager->view_start + BOOT_VISIBLE_TARGETS;
    if (end > manager->registry.count) end = manager->registry.count;
    for (UINTN i = manager->view_start; i < end; i++) draw_boot_target_row(manager, i);
    draw_text(manager, 64, 584, 1, "UP/DOWN SCROLL", &color_dim, 24);
    draw_text(manager, 484, 584, 1, "TARGETS", &color_dim, 12);
}

static void draw_detail(BootManager *manager) {
    const EFI_GRAPHICS_OUTPUT_BLT_PIXEL *state = manager->feedback_error ? &color_red : &color_cyan;
    char status_text[19] = "0x0000000000000000";
    static const char hex[] = "0123456789ABCDEF";
    fill_rect(manager, 790, 236, 422, 346, &color_surface);
    fill_rect(manager, 790, 236, 422, 2, &color_line);
    fill_rect(manager, 790, 236, 3, 346, &color_cyan);
    if (manager->ui_mode == UI_MODE_CONFIRM_RESTART ||
        manager->ui_mode == UI_MODE_CONFIRM_SHUTDOWN) {
        BOOLEAN restart = manager->ui_mode == UI_MODE_CONFIRM_RESTART;
        draw_text(manager, 816, 258, 2, "UEFI RESET SYSTEM", &color_cyan, 32);
        fill_rect(manager, 816, 300, 370, 1, &color_line);
        draw_text(manager, 816, 326, 2, restart ? "EFI RESET COLD" : "EFI RESET SHUTDOWN",
                  &color_text, 32);
        draw_text(manager, 816, 366, 1, "RUNTIME SERVICE: RESETSYSTEM", &color_dim, 38);
        draw_text(manager, 816, 404, 1,
                  restart ? "SYSTEM-WIDE COLD RESET" : "FIRMWARE POWER-OFF REQUEST",
                  &color_dim, 40);
        fill_rect(manager, 816, 444, 370, 1, &color_line);
        if (manager->feedback[0] != '\0')
            draw_text(manager, 816, 468, 1, manager->feedback, state, 46);
        return;
    }

    if (manager->ui_mode == UI_MODE_SYSTEM_CONTROLS) {
        draw_text(manager, 816, 258, 1, "FIRMWARE CONTROLS", &color_cyan, 24);
        if (manager->system_control_selected == 0) {
            draw_text(manager, 816, 292, 2, "RESTART SYSTEM", &color_text, 32);
            draw_text(manager, 816, 334, 1, "RESTARTS THROUGH UEFI RUNTIME", &color_text, 46);
            draw_text(manager, 816, 360, 1, "SERVICES, WITHOUT LOADING AN OS.", &color_text, 46);
        } else if (manager->system_control_selected == 1) {
            draw_text(manager, 816, 292, 2, "SHUT DOWN SYSTEM", &color_text, 32);
            draw_text(manager, 816, 334, 1, "REQUESTS FIRMWARE POWER-OFF", &color_text, 46);
            draw_text(manager, 816, 360, 1, "WITHOUT LOADING AN OS.", &color_text, 46);
        } else if (manager->system_control_selected == 2) {
            draw_text(manager, 816, 292, 2, "RETURN TO MENU", &color_text, 32);
            draw_text(manager, 816, 334, 1, "LEAVES THE SYSTEM UNCHANGED.", &color_text, 46);
        } else {
            draw_text(manager, 816, 292, 1, "OWNER KEY ENROLLMENT", &color_text, 40);
            draw_text(manager, 816, 326, 1,
                      manager->registry.secure_boot_enroll_policy == SECURE_BOOT_ENROLL_POLICY_MANUAL
                          ? "MANUAL POLICY ENABLED" : "POLICY DISABLED OR UNSUPPORTED",
                      manager->registry.secure_boot_enroll_policy == SECURE_BOOT_ENROLL_POLICY_MANUAL
                          ? &color_green : &color_orange, 46);
            draw_text(manager, 816, 360, 1, "REQUIRES A SECOND Y CONFIRMATION", &color_text, 42);
        }
        fill_rect(manager, 816, 412, 370, 1, &color_line);
        if (manager->feedback[0] != '\0')
            draw_text(manager, 816, 436, 1, manager->feedback, state, 46);
        draw_text(manager, 816, 510, 1, "RESTART AND SHUTDOWN REQUIRE CONFIRMATION", &color_dim, 46);
        return;
    }

    if (manager->ui_mode == UI_MODE_ENROLLMENT_LIST ||
        manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM ||
        manager->ui_mode == UI_MODE_ENROLLMENT_RESULT) {
        draw_text(manager, 816, 258, 1,
                  manager->ui_mode == UI_MODE_ENROLLMENT_LIST ? "DISCOVERY / POLICY" :
                  manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM ? "ELIGIBILITY REVIEW" : "FIRMWARE RESULT",
                  &color_cyan, 32);
        draw_text(manager, 816, 292, 1, "FIRMWARE", &color_dim, 12);
        draw_wrapped_text(manager, 888, 292, 1,
            secure_boot_state_name(&manager->firmware_secure_boot), &color_text, 48, 14, 2);
        draw_text(manager, 816, 330, 1, "POLICY", &color_dim, 12);
        draw_text(manager, 888, 330, 1,
            manager->registry.secure_boot_enroll_policy == SECURE_BOOT_ENROLL_POLICY_MANUAL ? "MANUAL" :
            manager->registry.secure_boot_enroll_policy == SECURE_BOOT_ENROLL_POLICY_OFF ? "OFF" :
            manager->registry.secure_boot_enroll_policy == SECURE_BOOT_ENROLL_POLICY_UNSUPPORTED_IF_SAFE ? "IF-SAFE UNSUPPORTED" : "FORCE UNSUPPORTED",
            manager->registry.secure_boot_enroll_policy == SECURE_BOOT_ENROLL_POLICY_MANUAL ? &color_green : &color_orange, 38);
        draw_text(manager, 816, 358, 1, "ACTION", &color_dim, 12);
        draw_text(manager, 888, 358, 1,
            manager->registry.secure_boot_enroll_action == SECURE_BOOT_ENROLL_ACTION_SHUTDOWN ? "SHUTDOWN" : "REBOOT",
            &color_text, 24);
        if (manager->ui_mode == UI_MODE_ENROLLMENT_LIST) {
            UINTN name_length = 0;
            const CHAR16 *name = secure_boot_enrollment_key_set_name(
                &manager->enrollment,
                manager->enrollment.selected_key_set, &name_length);
            char name_page[48];
            format_ucs2_name_page(name_page, sizeof(name_page), name,
                name_length, manager->enrollment.selected_name_page_offset,
                SECURE_BOOT_ENROLL_NAME_PAGE_UNITS);
            draw_text(manager, 816, 398, 1, "EXACT FILENAME CODE UNITS (HEX)",
                      &color_dim, 40);
            draw_text(manager, 816, 422, 1, name_page, &color_text, 48);
            BOOLEAN has_previous = manager->enrollment.selected_name_page_offset != 0;
            BOOLEAN has_next = name != 0 &&
                manager->enrollment.selected_name_page_offset <= name_length &&
                name_length - manager->enrollment.selected_name_page_offset >
                    SECURE_BOOT_ENROLL_NAME_PAGE_UNITS;
            draw_text(manager, 816, 450, 1,
                manager->enrollment.selected_name_review_complete
                    ? "COMPLETE NAME REVIEWED"
                    : "REVIEW EACH PAGE BEFORE PREPARATION",
                manager->enrollment.selected_name_review_complete
                    ? &color_green : &color_orange, 42);
            draw_text(manager, 816, 482, 1,
                has_previous ? "< PREVIOUS PAGE" : "PREVIOUS PAGE",
                has_previous ? &color_text : &color_dim, 22);
            draw_text(manager, 1000, 482, 1,
                has_next ? "NEXT PAGE >" : "NEXT PAGE",
                has_next ? &color_text : &color_dim, 20);
            if (manager->pointer_hover_action == 9 && has_previous)
                draw_focus_outline(manager, 808, 472, 174, 28, &color_cyan);
            else if (manager->pointer_hover_action == 10 && has_next)
                draw_focus_outline(manager, 992, 472, 174, 28, &color_cyan);
        }
        if (manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM) {
            char timeout_text[48];
            format_enrollment_timeout(timeout_text, &manager->registry);
            draw_text(manager, 816, 378, 1, "TIMEOUT", &color_dim, 10);
            draw_text(manager, 888, 378, 1, timeout_text, &color_text, 42);
            draw_text(manager, 816, 396, 1, "INPUT IDENTITY / SHA-256",
                      &color_dim, 32);
            static const char *const hash_labels[3] = {
                "db.auth", "KEK.auth", "PK.auth"
            };
            for (UINTN i = 0; i < 3; i++) {
                UINT32 y = 410 + (UINT32)i * 34;
                draw_text(manager, 816, y, 1, hash_labels[i], &color_text, 12);
                draw_text(manager, 816, y + 12, 1,
                    manager->enrollment.inputs[i].sha256, &color_blue, 64);
            }
            UINTN name_length = 0;
            const CHAR16 *name = secure_boot_enrollment_key_set_name(
                &manager->enrollment,
                manager->enrollment.selected_key_set, &name_length);
            UINTN page_offset = manager->enrollment.selected_name_page_offset;
            BOOLEAN has_previous = page_offset != 0;
            BOOLEAN has_next = name != 0 && page_offset <= name_length &&
                name_length - page_offset > SECURE_BOOT_ENROLL_NAME_PAGE_UNITS;
            draw_text(manager, 816, 514, 1, "REVIEW KEY SET NAME PAGES",
                      &color_dim, 36);
            draw_text(manager, 816, 538, 1,
                has_previous ? "< PREVIOUS NAME PAGE" : "PREVIOUS NAME PAGE",
                has_previous ? &color_text : &color_dim, 24);
            draw_text(manager, 1000, 538, 1,
                has_next ? "NEXT NAME PAGE >" : "NEXT NAME PAGE",
                has_next ? &color_text : &color_dim, 22);
            if (manager->pointer_hover_action == 9 && has_previous)
                draw_focus_outline(manager, 808, 528, 184, 28, &color_cyan);
            else if (manager->pointer_hover_action == 10 && has_next)
                draw_focus_outline(manager, 992, 528, 174, 28, &color_cyan);
        } else if (manager->ui_mode == UI_MODE_ENROLLMENT_RESULT) {
            static const char *const labels[3] = {"db", "KEK", "PK"};
            char set_status_hex[19], read_status_hex[19];
            for (UINTN i = 0; i < 3; i++) {
                UINT32 y = 388 + (UINT32)i * 42;
                const char *set_status = "NOT ATTEMPTED";
                const char *read_status = "NOT ATTEMPTED";
                if (manager->enrollment.result.set_attempted[i]) {
                    format_status_hex(set_status_hex,
                                      manager->enrollment.result.set_status[i]);
                    set_status = set_status_hex;
                }
                if (manager->enrollment.result.readback_attempted[i]) {
                    format_status_hex(read_status_hex,
                                      manager->enrollment.result.readback_status[i]);
                    read_status = read_status_hex;
                }
                draw_text(manager, 816, y, 1, labels[i], &color_text, 6);
                draw_text(manager, 864, y, 1, "SET", &color_dim, 6);
                draw_text(manager, 900, y, 1, set_status, &color_blue, 20);
                draw_text(manager, 1010, y, 1, "READ", &color_dim, 7);
                draw_text(manager, 1054, y, 1, read_status, &color_blue, 24);
                draw_text(manager, 864, y + 15, 1,
                          enrollment_readback_state(&manager->enrollment.result, i),
                          manager->enrollment.result.readback_matches_expected[i]
                              ? &color_green : &color_orange, 34);
            }
            char dbx_status_hex[19];
            const char *dbx_status = "NOT ATTEMPTED";
            if (manager->enrollment.result.dbx_readback_attempted) {
                format_status_hex(dbx_status_hex,
                                  manager->enrollment.result.dbx_readback_status);
                dbx_status = dbx_status_hex;
            }
            draw_text(manager, 816, 512, 1, "DBX", &color_dim, 5);
            draw_text(manager, 858, 512, 1,
                      enrollment_dbx_state(&manager->enrollment.result),
                      manager->enrollment.result.dbx_unchanged_verified
                          ? &color_green : &color_orange, 58);
            draw_text(manager, 1050, 512, 1, dbx_status, &color_blue, 20);
        } else {
            draw_text(manager, 816, 396, 1, "DBX INPUT BLOCKS THIS FLOW", &color_orange, 42);
            draw_text(manager, 816, 426, 1, "NO OTHER VOLUME IS SEARCHED", &color_text, 42);
            static const char firmware_warning[] = "VIRTUAL FIRMWARE CANNOT PROVE PRESENCE";
            draw_text(manager, 816, 456, 1, firmware_warning, &color_orange,
                      sizeof(firmware_warning) - 1);
        }
        fill_rect(manager, 816, 526, 370, 1, &color_line);
        draw_wrapped_text(manager, 816, 534, 1,
            manager->enrollment.status_text[0] ? manager->enrollment.status_text : manager->feedback,
            manager->feedback_error ? &color_orange : &color_green, 58, 14, 2);
        return;
    }

    draw_text(manager, 816, 258, 2, "SELECTED BOOT TARGET", &color_cyan, 32);
    if (manager->registry.count != 0 && manager->selected < manager->registry.count) {
        const BootTarget *entry = &manager->registry.entries[manager->selected];
        draw_wrapped_text(manager, 816, 290, 2,
                          boot_target_text(entry, entry->title),
                          &color_text, 32, 18, 4);
        draw_text(manager, 816, 366, 1, target_category_name(entry->category), &color_blue, 44);
        draw_text(manager, 816, 390, 1, "SOURCE", &color_dim, 12);
        draw_text(manager, 900, 390, 1, target_source_name(entry->source), &color_text, 20);
        draw_text(manager, 816, 414, 1, "VOLUME", &color_dim, 12);
        draw_text(manager, 888, 414, 1, target_volume_name(entry->volume_role), &color_text, 24);
        draw_text(manager, 816, 438, 1, "EFI PATH", &color_dim, 12);
        draw_wrapped_text(manager, 888, 438, 1,
                          boot_target_text(entry, entry->path),
                          &color_blue, 52, 14, 2);
        if (entry->identity_ambiguous) {
            draw_text(manager, 816, 506, 1,
                      entry->volume_identity_ambiguous
                          ? "DUPLICATE PARTITION ID; AUTO-BOOT DISABLED"
                          : "AMBIGUOUS ENTRY ID; AUTO-BOOT DISABLED",
                      &color_red, 46);
        }
        if (manager->registry.default_available && manager->selected == manager->registry.default_index)
            draw_text(manager, 816, 506, 1, "CONFIGURED AUTOMATIC DEFAULT", &color_green, 36);
    } else {
        draw_text(manager, 816, 292, 1, "NO TARGET IS AVAILABLE", &color_orange, 34);
    }
    fill_rect(manager, 816, 526, 370, 1, &color_line);
    if (manager->feedback[0] != '\0') {
        draw_wrapped_text(manager, 816, 532, 1, manager->feedback, state, 58, 10, 2);
    } else {
        draw_text(manager, 816, 532, 1, "R RESCAN  |  NO AUTOMATIC PROMOTION", &color_dim, 50);
    }
    if (manager->feedback_operation != LAUNCH_OPERATION_NONE) {
        draw_text(manager, 816, 552, 1, "OPERATION:", &color_dim, 14);
        draw_text(manager, 888, 552, 1,
                  launch_operation_name(manager->feedback_operation),
                  manager->feedback_error ? &color_orange : &color_green, 28);
    }
    if (manager->feedback_status_valid) {
        for (UINTN digit = 0; digit < 16; digit++)
            status_text[17 - digit] = hex[(manager->feedback_status >> (digit * 4)) & 0xF];
        draw_text(manager, 816, 562, 1, "UEFI STATUS", &color_dim, 16);
        draw_text(manager, 900, 562, 1, status_text, state, 20);
    }
    if (manager->feedback_secondary_status_valid) {
        for (UINTN digit = 0; digit < 16; digit++)
            status_text[17 - digit] = hex[(manager->feedback_secondary_status >> (digit * 4)) & 0xF];
        draw_text(manager, 816, 572, 1, "SECONDARY STATUS:", &color_dim, 22);
        draw_text(manager, 960, 572, 1,
                  launch_operation_name(manager->feedback_secondary_operation), &color_orange, 20);
        draw_text(manager, 1088, 572, 1, status_text, &color_red, 20);
    }
    if (manager->feedback_tertiary_status_valid) {
        for (UINTN digit = 0; digit < 16; digit++)
            status_text[17 - digit] = hex[(manager->feedback_tertiary_status >> (digit * 4)) & 0xF];
        draw_text(manager, 816, 582, 1, "ADDITIONAL STATUS:", &color_dim, 22);
        draw_text(manager, 960, 582, 1,
                  launch_operation_name(manager->feedback_tertiary_operation),
                  &color_orange, 20);
        draw_text(manager, 1088, 582, 1, status_text, &color_red, 20);
    }
}

static void pointer_cursor_restore(BootManager *manager) {
    if (manager == 0 || !manager->pointer_cursor_drawn ||
        manager->render_buffer == 0)
        return;
    for (UINT32 row = 0; row < manager->pointer_cursor_drawn_height; row++) {
        UINTN start = (UINTN)(manager->pointer_y + row) * manager->width +
            manager->pointer_x;
        for (UINT32 column = 0; column < manager->pointer_cursor_drawn_width; column++)
            manager->render_buffer[start + column] =
                manager->pointer_underlay[row * BOOT_POINTER_CURSOR_WIDTH + column];
    }
    manager->pointer_cursor_drawn = 0;
    manager->pointer_cursor_drawn_width = 0;
    manager->pointer_cursor_drawn_height = 0;
}

static BOOLEAN pointer_text_view(const BootManager *manager) {
    return manager != 0 && (!manager->graphics_active ||
        manager->ui_mode == UI_MODE_TARGET_INFORMATION);
}

static void pointer_text_cursor_failure(BootManager *manager, EFI_STATUS status) {
    if (manager == 0 || status == EFI_SUCCESS) return;
    if (manager->pointer_failure_status != EFI_SUCCESS) return;
    if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
    manager->pointer_failure_status = status;
    ui_set_diagnostic(manager,
        "TEXT POINTER CURSOR UNAVAILABLE; HOVER SELECTION REMAINS ACTIVE",
        LAUNCH_OPERATION_NONE, status, 1);
}

static void pointer_text_cursor_restore(BootManager *manager) {
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *output;
    EFI_STATUS status;
    if (manager == 0 || !manager->pointer_text_cursor_saved ||
        manager->system_table == 0 || manager->system_table->ConOut == 0)
        return;
    output = manager->system_table->ConOut;
    if (output->SetCursorPosition == 0 || output->EnableCursor == 0) {
        pointer_text_cursor_failure(manager, EFI_UNSUPPORTED);
        return;
    }
    status = output->SetCursorPosition(output,
        manager->pointer_text_original_column, manager->pointer_text_original_row);
    if (status != EFI_SUCCESS) {
        pointer_text_cursor_failure(manager, status);
        return;
    }
    status = output->EnableCursor(output, manager->pointer_text_cursor_was_visible);
    if (status == EFI_SUCCESS) manager->pointer_text_cursor_saved = 0;
    else pointer_text_cursor_failure(manager, status);
}

static void pointer_text_cursor_paint(BootManager *manager) {
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *output;
    EFI_SIMPLE_TEXT_OUTPUT_MODE *mode;
    UINT32 surface_width, surface_height;
    UINTN column, row;
    if (manager == 0 || manager->pointer_text_columns == 0 ||
        manager->pointer_text_rows == 0 ||
        (!manager->simple_pointer_enabled && !manager->absolute_pointer_enabled) ||
        !manager->pointer_position_valid || manager->system_table == 0 ||
        manager->system_table->ConOut == 0)
        return;
    output = manager->system_table->ConOut;
    mode = output->Mode;
    if (mode == 0 || output->SetCursorPosition == 0 || output->EnableCursor == 0) {
        pointer_text_cursor_failure(manager, EFI_UNSUPPORTED);
        return;
    }
    surface_width = pointer_surface_width(manager);
    surface_height = pointer_surface_height(manager);
    if (surface_width == 0 || surface_height == 0) return;
    if (manager->pointer_text_columns > UINT64_MAX / surface_width ||
        manager->pointer_text_rows > UINT64_MAX / surface_height)
        return;
    if (!manager->pointer_text_cursor_saved) {
        manager->pointer_text_original_column = mode->CursorColumn;
        manager->pointer_text_original_row = mode->CursorRow;
        manager->pointer_text_cursor_was_visible = mode->CursorVisible;
        manager->pointer_text_cursor_saved = 1;
    }
    column = (UINTN)(((UINT64)manager->pointer_x * manager->pointer_text_columns) /
                     surface_width);
    row = (UINTN)(((UINT64)manager->pointer_y * manager->pointer_text_rows) /
                  surface_height);
    if (column >= manager->pointer_text_columns)
        column = manager->pointer_text_columns - 1;
    if (row >= manager->pointer_text_rows) row = manager->pointer_text_rows - 1;
    if (mode->CursorColumn == column && mode->CursorRow == row && mode->CursorVisible)
        return;
    EFI_STATUS status = output->SetCursorPosition(output, column, row);
    if (status != EFI_SUCCESS) {
        pointer_text_cursor_failure(manager, status);
        return;
    }
    status = output->EnableCursor(output, 1);
    if (status != EFI_SUCCESS) pointer_text_cursor_failure(manager, status);
}

static void pointer_cursor_paint(BootManager *manager) {
    static const UINT16 outline[BOOT_POINTER_CURSOR_HEIGHT] = {
        0x200, 0x300, 0x380, 0x3C0, 0x3E0, 0x3F0, 0x3F8,
        0x3FC, 0x3F8, 0x3D8, 0x318, 0x018, 0x00C, 0x006
    };
    static const UINT16 fill[BOOT_POINTER_CURSOR_HEIGHT] = {
        0x200, 0x300, 0x380, 0x3C0, 0x3E0, 0x3F0, 0x3F8,
        0x3F0, 0x3E0, 0x3C0, 0x380, 0x018, 0x00C, 0x006
    };
    UINT32 width, height;
    if (manager != 0 && !pointer_text_view(manager))
        pointer_text_cursor_restore(manager);
    if (pointer_text_view(manager)) {
        pointer_text_cursor_paint(manager);
        return;
    }
    if (manager == 0 || !manager->graphics_active || manager->render_buffer == 0 ||
        (!manager->simple_pointer_enabled && !manager->absolute_pointer_enabled) ||
        !manager->pointer_position_valid || manager->pointer_cursor_drawn ||
        manager->pointer_x >= manager->width || manager->pointer_y >= manager->height)
        return;
    width = manager->width - manager->pointer_x;
    if (width > BOOT_POINTER_CURSOR_WIDTH) width = BOOT_POINTER_CURSOR_WIDTH;
    height = manager->height - manager->pointer_y;
    if (height > BOOT_POINTER_CURSOR_HEIGHT) height = BOOT_POINTER_CURSOR_HEIGHT;
    for (UINT32 row = 0; row < height; row++) {
        UINTN start = (UINTN)(manager->pointer_y + row) * manager->width +
            manager->pointer_x;
        for (UINT32 column = 0; column < width; column++) {
            UINTN underlay = row * BOOT_POINTER_CURSOR_WIDTH + column;
            UINT16 bit = (UINT16)(1U << (BOOT_POINTER_CURSOR_WIDTH - column - 1));
            manager->pointer_underlay[underlay] = manager->render_buffer[start + column];
            if ((outline[row] & bit) != 0)
                manager->render_buffer[start + column] =
                    (fill[row] & bit) != 0 ? color_text : color_black;
        }
    }
    manager->pointer_cursor_drawn_width = width;
    manager->pointer_cursor_drawn_height = height;
    manager->pointer_cursor_drawn = 1;
}

static BOOLEAN pointer_cursor_present(BootManager *manager) {
    if (manager == 0 || !manager->pointer_cursor_drawn) return 1;
    return present_region(manager, manager->pointer_x, manager->pointer_y,
                          manager->pointer_cursor_drawn_width,
                          manager->pointer_cursor_drawn_height);
}

static BOOLEAN pointer_cursor_intersects(BootManager *manager, UINT32 x, UINT32 y,
                                         UINT32 width, UINT32 height) {
    UINT32 cursor_right, cursor_bottom, right, bottom;
    if (manager == 0 || !manager->pointer_cursor_drawn || width == 0 || height == 0)
        return 0;
    cursor_right = manager->pointer_x + manager->pointer_cursor_drawn_width;
    cursor_bottom = manager->pointer_y + manager->pointer_cursor_drawn_height;
    right = x + width;
    bottom = y + height;
    return manager->pointer_x < right && x < cursor_right &&
           manager->pointer_y < bottom && y < cursor_bottom;
}

static void pointer_cursor_hide(BootManager *manager) {
    UINT32 x, y, width, height;
    if (manager == 0) return;
    pointer_text_cursor_restore(manager);
    if (!manager->pointer_cursor_drawn) return;
    x = manager->pointer_x;
    y = manager->pointer_y;
    width = manager->pointer_cursor_drawn_width;
    height = manager->pointer_cursor_drawn_height;
    pointer_cursor_restore(manager);
    if (manager->graphics_active && width != 0 && height != 0 &&
        !present_region(manager, x, y, width, height))
        pointer_disable_graphics(manager);
}

void ui_initialize(BootManager *manager) {
    EFI_STATUS status;
    UINT64 framebuffer_bytes;
    void *interface = 0;
    BOOLEAN cursor_was_drawn;
    UINT32 old_cursor_x, old_cursor_y, old_cursor_width, old_cursor_height;
    if (manager == 0 || manager->system_table == 0 ||
        manager->system_table->BootServices == 0 ||
        manager->registry.resource_ownership_uncertain)
        return;
    draw_ok = 0;
    manager->ui_graphics_status = EFI_SUCCESS;
    cursor_was_drawn = manager->pointer_cursor_drawn;
    old_cursor_x = manager->pointer_x;
    old_cursor_y = manager->pointer_y;
    old_cursor_width = manager->pointer_cursor_drawn_width;
    old_cursor_height = manager->pointer_cursor_drawn_height;
    if (cursor_was_drawn) {
        pointer_cursor_restore(manager);
        if (manager->graphics_active)
            (void)present_region(manager, old_cursor_x, old_cursor_y,
                                 old_cursor_width, old_cursor_height);
    }
    pointer_text_cursor_restore(manager);
    pointer_rebase_to_logical(manager);
    if (retained_render_buffer != 0) {
        block_rendering_after_release_failure(manager, EFI_ACCESS_DENIED);
        return;
    }
    manager->graphics = 0;
    manager->graphics_active = 0;
    if (manager->system_table->BootServices->LocateProtocol == 0) return;
    status = manager->system_table->BootServices->LocateProtocol(&graphics_guid, 0,
                                                                  &interface);
    if (status != EFI_SUCCESS || interface == 0) return;
    manager->graphics = interface;
    if (manager->graphics->Mode == 0 ||
        manager->graphics->Mode->Info == 0 || manager->graphics->Blt == 0) return;
    manager->width = manager->graphics->Mode->Info->HorizontalResolution;
    manager->height = manager->graphics->Mode->Info->VerticalResolution;
    if (manager->width < 640 || manager->height < 480) return;
    if (manager->width > MAX_FRAMEBUFFER_BYTES /
        (sizeof(EFI_GRAPHICS_OUTPUT_BLT_PIXEL) * manager->height)) return;
    framebuffer_bytes = (UINT64)manager->width * manager->height * sizeof(EFI_GRAPHICS_OUTPUT_BLT_PIXEL);
    if (manager->render_buffer_bytes != (UINTN)framebuffer_bytes) {
        if (manager->render_buffer != 0) {
            status = release_render_buffer(manager);
            if (EFI_ERROR(status)) return;
        }
        if (manager->system_table->BootServices->AllocatePool == 0) return;
        void *allocation = 0;
        status = manager->system_table->BootServices->AllocatePool(
            EFI_LOADER_DATA, (UINTN)framebuffer_bytes, &allocation);
        if (status != EFI_SUCCESS) {
            manager->ui_graphics_status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
            return;
        }
        if (allocation == 0) {
            manager->ui_graphics_status = EFI_COMPROMISED_DATA;
            return;
        }
        manager->render_buffer = allocation;
        manager->render_buffer_bytes = (UINTN)framebuffer_bytes;
    }
    {
        UINT32 sx = (UINT32)((UINT64)manager->width * 256 / LOGICAL_WIDTH);
        UINT32 sy = (UINT32)((UINT64)manager->height * 256 / LOGICAL_HEIGHT);
        scale_q8 = sx < sy ? sx : sy;
    }
    if (scale_q8 == 0) scale_q8 = 1;
    offset_x = (manager->width - (UINT32)(((UINT64)LOGICAL_WIDTH * scale_q8) >> 8)) / 2;
    offset_y = (manager->height - (UINT32)(((UINT64)LOGICAL_HEIGHT * scale_q8) >> 8)) / 2;
    draw_ok = 1;
    if (!fill_physical(manager, 0, 0, manager->width, manager->height, &color_black) ||
        !present_frame(manager)) return;
    manager->graphics_active = 1;
    if (manager->pointer_position_valid) {
        manager->pointer_x_q8 = (UINT64)offset_x * 256 +
            manager->pointer_x_q8 * scale_q8 / 256;
        manager->pointer_y_q8 = (UINT64)offset_y * 256 +
            manager->pointer_y_q8 * scale_q8 / 256;
        manager->pointer_x_q8 = pointer_clamp_q8(manager->pointer_x_q8, manager->width);
        manager->pointer_y_q8 = pointer_clamp_q8(manager->pointer_y_q8, manager->height);
        manager->pointer_x = (UINT32)(manager->pointer_x_q8 >> 8);
        manager->pointer_y = (UINT32)(manager->pointer_y_q8 >> 8);
    }
}

EFI_STATUS ui_shutdown(BootManager *manager) {
    EFI_STATUS status;
    if (manager == 0 || manager->system_table == 0 || manager->system_table->BootServices == 0)
        return EFI_INVALID_PARAMETER;
    pointer_cursor_hide(manager);
    if (manager->render_buffer != 0) {
        status = release_render_buffer(manager);
        if (EFI_ERROR(status)) return status;
    }
    pointer_disable_graphics(manager);
    draw_ok = 0;
    return EFI_SUCCESS;
}

void ui_set_feedback(BootManager *manager, const char *message, BOOLEAN is_error) {
    UINTN i = 0;
    while (i + 1 < BOOT_FEEDBACK_SIZE && message[i] != '\0') {
        manager->feedback[i] = message[i];
        i++;
    }
    manager->feedback[i] = '\0';
    manager->feedback_error = is_error;
    manager->feedback_operation = LAUNCH_OPERATION_NONE;
    manager->feedback_status = EFI_SUCCESS;
    manager->feedback_status_valid = 0;
    manager->feedback_secondary_status = EFI_SUCCESS;
    manager->feedback_secondary_operation = LAUNCH_OPERATION_NONE;
    manager->feedback_secondary_status_valid = 0;
    manager->feedback_tertiary_status = EFI_SUCCESS;
    manager->feedback_tertiary_operation = LAUNCH_OPERATION_NONE;
    manager->feedback_tertiary_status_valid = 0;
}

void ui_set_diagnostic(BootManager *manager, const char *message,
                       LaunchOperation operation, EFI_STATUS status, BOOLEAN is_error) {
    ui_set_feedback(manager, message, is_error);
    manager->feedback_operation = operation;
    manager->feedback_status = status;
    manager->feedback_status_valid = 1;
}

void ui_set_diagnostic_secondary(BootManager *manager, LaunchOperation operation,
                                 EFI_STATUS status) {
    manager->feedback_secondary_operation = operation;
    manager->feedback_secondary_status = status;
    manager->feedback_secondary_status_valid = 1;
}

void ui_set_diagnostic_tertiary(BootManager *manager, LaunchOperation operation,
                                EFI_STATUS status) {
    manager->feedback_tertiary_operation = operation;
    manager->feedback_tertiary_status = status;
    manager->feedback_tertiary_status_valid = 1;
}

static UINT32 render_countdown(BootManager *manager, BOOLEAN force_full) {
    UINT32 bar_x = 64;
    UINT32 bar_y = 610;
    UINT32 bar_width = 690;
    UINT64 remaining = manager->remaining_ms;
    UINT64 total = (UINT64)manager->registry.timeout_seconds * 1000;
    UINT32 filled = manager->countdown_active && total != 0
        ? (UINT32)((UINT64)bar_width * remaining / total) : 0;
    UINT32 seconds = 0;
    UINT32 label_state = 0;
    UINT64 label_key;
    UINT64 bar_key;
    BOOLEAN label_changed, bar_changed;
    UINT32 changes = 0;

    if (manager->countdown_active) {
        seconds = (UINT32)((remaining + 999) / 1000);
        label_state = 1;
    } else if (manager->countdown_cancelled) {
        label_state = 2;
    }

    if (!manager->graphics_active) return 0;
    label_key = ((UINT64)label_state << 32) | seconds;
    label_changed = force_full || label_key != rendered_countdown_label_key;
    if (label_changed) {
        char countdown[32] = "AUTO-BOOT DISABLED";
        if (manager->countdown_active) {
            UINTN pos = 0, digits = 0;
            UINT32 remaining_seconds = seconds;
            char number[10];
            const char prefix[] = "AUTO-BOOT IN ";
            while (prefix[pos] != '\0') { countdown[pos] = prefix[pos]; pos++; }
            do {
                number[digits++] = (char)('0' + remaining_seconds % 10);
                remaining_seconds /= 10;
            } while (remaining_seconds != 0 && digits < sizeof(number));
            while (digits > 0) countdown[pos++] = number[--digits];
            countdown[pos] = '\0';
        } else if (manager->countdown_cancelled) {
            const char cancelled[] = "AUTO-BOOT CANCELLED";
            UINTN i = 0;
            while (cancelled[i] != '\0') { countdown[i] = cancelled[i]; i++; }
            countdown[i] = '\0';
        }
        fill_rect(manager, bar_x, bar_y - 25, bar_width, 16, &color_black);
        draw_text(manager, bar_x, bar_y - 24, 1, countdown,
                  manager->countdown_active ? &color_yellow : &color_dim, 28);
        rendered_countdown_label_key = label_key;
        changes |= COUNTDOWN_LABEL_CHANGED;
    }

    bar_key = ((UINT64)(manager->countdown_active != 0) << 32) | filled;
    bar_changed = force_full || bar_key != rendered_countdown_bar_key;
    if (bar_changed) {
        UINT32 previous_filled = (UINT32)rendered_countdown_bar_key;
        BOOLEAN previous_active = rendered_countdown_bar_key != UINT64_MAX &&
            (rendered_countdown_bar_key >> 32) != 0;
        if (force_full || rendered_countdown_bar_key == UINT64_MAX ||
            previous_active != (manager->countdown_active != 0)) {
            fill_rect(manager, bar_x, bar_y, bar_width, 5, &color_line);
            if (manager->countdown_active && filled > 0)
                fill_rect(manager, bar_x, bar_y, filled, 5, &color_cyan);
        } else if (filled < previous_filled) {
            fill_rect(manager, bar_x + filled, bar_y,
                      previous_filled - filled, 5, &color_line);
        } else if (filled > previous_filled) {
            fill_rect(manager, bar_x + previous_filled, bar_y,
                      filled - previous_filled, 5, &color_cyan);
        }
        rendered_countdown_bar_key = bar_key;
        changes |= COUNTDOWN_BAR_CHANGED;
    }
    return changes;
}

void ui_draw_countdown(BootManager *manager) {
    if (!manager->graphics_active) return;
    manager->ui_graphics_status = EFI_SUCCESS;
    UINT32 x = px(64, offset_x);
    UINT32 y = px(585, offset_y);
    UINT32 width = extent(690);
    UINT32 height = extent(30);
    UINT32 bar_y = px(610, offset_y);
    UINT32 bar_height = extent(5);
    BOOLEAN cursor_on_label = pointer_cursor_intersects(manager, x, y, width, height);
    BOOLEAN cursor_on_bar = pointer_cursor_intersects(manager, x, bar_y, width, bar_height);
    pointer_cursor_restore(manager);
    draw_ok = 1;
    UINT32 changes = render_countdown(manager, 0);
    BOOLEAN presented = 1;
    if ((changes & COUNTDOWN_LABEL_CHANGED) != 0)
        presented = present_region(manager, x, y, width, height);
    else if ((changes & COUNTDOWN_BAR_CHANGED) != 0)
        presented = present_region(manager, x, bar_y, width, bar_height);
    pointer_cursor_paint(manager);
    if (presented &&
        (((changes & COUNTDOWN_LABEL_CHANGED) != 0 && cursor_on_label) ||
         ((changes & COUNTDOWN_BAR_CHANGED) != 0 && cursor_on_bar)))
        presented = pointer_cursor_present(manager);
    if (!draw_ok || !presented) {
        pointer_cursor_restore(manager);
        pointer_disable_graphics(manager);
        ui_draw_text(manager);
    }
}

void ui_draw(BootManager *manager) {
    static const INTN star_positions[][2] = {{110,118},{708,124},{770,182},{1184,214},{150,216}};
    if (manager->ui_mode == UI_MODE_TARGET_INFORMATION) {
        pointer_cursor_hide(manager);
        ui_draw_text(manager);
        return;
    }
    if (!manager->graphics_active) {
        pointer_cursor_hide(manager);
        ui_draw_text(manager);
        return;
    }
    manager->ui_graphics_status = EFI_SUCCESS;
    pointer_cursor_restore(manager);
    draw_ok = 1;
    draw_frame(manager);
    for (UINTN i = 0; i < sizeof(star_positions) / sizeof(star_positions[0]); i++)
        fill_rect(manager, (UINT32)star_positions[i][0], (UINT32)star_positions[i][1], 2, 2, &color_blue);
    draw_entry_list(manager);
    draw_detail(manager);
    fill_rect(manager, 64, 590, 1148, 1, &color_line);
    (void)render_countdown(manager, 1);
    if (manager->ui_mode == UI_MODE_BOOT_MENU)
        draw_boot_footer(manager);
    else if (manager->ui_mode == UI_MODE_SYSTEM_CONTROLS)
        draw_text(manager, 64, 638, 2, "UP/DOWN MOVE   ENTER SELECT   ESC BACK TO BOOT MENU", &color_text, 68);
    else if (manager->ui_mode == UI_MODE_ENROLLMENT_LIST)
        draw_text(manager, 64, 638, 2, "UP/DOWN CHOOSE KEY SET   ENTER REVIEW   ESC CANCEL", &color_text, 68);
    else if (manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM)
        draw_text(manager, 64, 638, 2, "Y AUTHORIZE THIS TRUST CHANGE   N OR ESC CANCEL", &color_text, 68);
    else if (manager->ui_mode == UI_MODE_ENROLLMENT_RESULT)
        draw_text(manager, 64, 638, 2, "ENTER / ESC RETURN TO CONTROLS   USE RESTART OR SHUTDOWN", &color_text, 68);
    else
        draw_text(manager, 64, 638, 2, "Y CONFIRM   N OR ESC CANCEL   NO BOOT TARGET WILL START", &color_text, 68);
    draw_text(manager, 1080, 644, 1, "VESPERBOOT", &color_dim, 20);
    pointer_cursor_paint(manager);
    if (!draw_ok || !present_frame(manager)) {
        pointer_cursor_restore(manager);
        pointer_disable_graphics(manager);
        ui_draw_text(manager);
    }
}

typedef struct {
    UINT32 x;
    UINT32 y;
    UINT32 width;
    UINT32 height;
} PointerDirtyRegion;

static UINT32 pointer_surface_width(const BootManager *manager) {
    return manager->graphics_active && manager->width != 0
        ? manager->width : LOGICAL_WIDTH;
}

static UINT32 pointer_surface_height(const BootManager *manager) {
    return manager->graphics_active && manager->height != 0
        ? manager->height : LOGICAL_HEIGHT;
}

static UINT32 pointer_map_absolute(UINT64 value, UINT64 minimum,
                                   UINT64 maximum, UINT32 extent_value) {
    UINT64 span, delta, quotient, remainder;
    UINT32 limit, low = 0, high;
    if (extent_value <= 1 || maximum <= minimum) return 0;
    if (value <= minimum) return 0;
    if (value >= maximum) return extent_value - 1;
    span = maximum - minimum;
    delta = value - minimum;
    limit = extent_value - 1;
    quotient = span / limit;
    remainder = span % limit;
    high = limit;
    while (low < high) {
        UINT32 middle = low + (high - low + 1) / 2;
        UINT64 threshold = quotient * middle +
            (remainder * middle + limit - 1) / limit;
        if (delta >= threshold) low = middle;
        else high = middle - 1;
    }
    return low;
}

static EFI_STATUS pointer_relative_axis_delta(INT32 movement, UINT64 resolution,
                                               UINT32 surface_dimension,
                                               UINT64 *saved_resolution,
                                               UINT32 *saved_surface_dimension,
                                               UINT64 *remainder,
                                               BOOLEAN *remainder_negative,
                                               INT64 *delta_q8_out) {
    UINT64 magnitude, factor, product, whole, fraction, prior;
    BOOLEAN negative;
    if (saved_resolution == 0 || saved_surface_dimension == 0 ||
        remainder == 0 || remainder_negative == 0 || delta_q8_out == 0)
        return EFI_INVALID_PARAMETER;
    *delta_q8_out = 0;
    if (*saved_resolution != resolution ||
        *saved_surface_dimension != surface_dimension) {
        *saved_resolution = resolution;
        *saved_surface_dimension = surface_dimension;
        *remainder = 0;
        *remainder_negative = 0;
    }
    if (resolution == 0 || surface_dimension == 0 || movement == 0)
        return EFI_SUCCESS;
    factor = ((UINT64)surface_dimension * 256 + 25) / 50;
    if (factor == 0) return EFI_SUCCESS;
    negative = movement < 0;
    magnitude = negative ? (UINT64)(-(INT64)movement) : (UINT64)movement;
    if (magnitude > UINT64_MAX / factor) return EFI_BAD_BUFFER_SIZE;
    product = magnitude * factor;
    whole = product / resolution;
    fraction = product % resolution;
    prior = *remainder;

    if (prior == 0) {
        *remainder = fraction;
        *remainder_negative = negative;
    } else if (*remainder_negative == negative) {
        if (fraction != 0 && fraction >= resolution - prior) {
            whole++;
            *remainder = fraction - (resolution - prior);
        } else {
            *remainder = prior + fraction;
        }
    } else if (fraction >= prior) {
        *remainder = fraction - prior;
        *remainder_negative = negative;
    } else if (whole != 0) {
        whole--;
        *remainder = resolution - (prior - fraction);
        *remainder_negative = negative;
    } else {
        *remainder = prior - fraction;
    }
    if (*remainder == 0) *remainder_negative = 0;
    if (whole > (UINT64)INT64_MAX) return EFI_BAD_BUFFER_SIZE;
    *delta_q8_out = negative ? -(INT64)whole : (INT64)whole;
    return EFI_SUCCESS;
}

static UINT64 pointer_clamp_q8(UINT64 position, UINT32 dimension) {
    UINT64 maximum = dimension <= 1 ? 0 : ((UINT64)dimension - 1) * 256;
    return position > maximum ? maximum : position;
}

static void pointer_apply_axis(UINT64 *position_q8, UINT32 dimension, INT64 delta_q8) {
    UINT64 position, maximum, magnitude;
    if (position_q8 == 0 || dimension == 0) return;
    position = pointer_clamp_q8(*position_q8, dimension);
    maximum = dimension <= 1 ? 0 : ((UINT64)dimension - 1) * 256;
    if (delta_q8 < 0) {
        magnitude = (UINT64)(-delta_q8);
        position = magnitude > position ? 0 : position - magnitude;
    } else {
        magnitude = (UINT64)delta_q8;
        position = magnitude > maximum - position ? maximum : position + magnitude;
    }
    *position_q8 = position;
}

static BOOLEAN pointer_logical_position(const BootManager *manager,
                                        UINT32 *logical_x, UINT32 *logical_y) {
    UINT32 x, y;
    if (manager == 0 || logical_x == 0 || logical_y == 0 ||
        !manager->pointer_position_valid)
        return 0;
    x = (UINT32)(manager->pointer_x_q8 >> 8);
    y = (UINT32)(manager->pointer_y_q8 >> 8);
    if (!manager->graphics_active) {
        if (x >= LOGICAL_WIDTH || y >= LOGICAL_HEIGHT) return 0;
        *logical_x = x;
        *logical_y = y;
        return 1;
    }
    if (scale_q8 == 0 || x < offset_x || y < offset_y ||
        x >= px(LOGICAL_WIDTH, offset_x) || y >= px(LOGICAL_HEIGHT, offset_y))
        return 0;
    *logical_x = (UINT32)(((UINT64)(x - offset_x) * 256) / scale_q8);
    *logical_y = (UINT32)(((UINT64)(y - offset_y) * 256) / scale_q8);
    if (*logical_x >= LOGICAL_WIDTH) *logical_x = LOGICAL_WIDTH - 1;
    if (*logical_y >= LOGICAL_HEIGHT) *logical_y = LOGICAL_HEIGHT - 1;
    return 1;
}

typedef enum {
    POINTER_HIT_NONE = 0,
    POINTER_HIT_BOOT_TARGET,
    POINTER_HIT_CONTROL,
    POINTER_HIT_ENROLLMENT_SET,
    POINTER_HIT_ENROLLMENT_NAME_PREVIOUS,
    POINTER_HIT_ENROLLMENT_NAME_NEXT,
    POINTER_HIT_CONFIRM,
    POINTER_HIT_CANCEL,
    POINTER_HIT_ENROLLMENT_RETURN,
    POINTER_HIT_INFORMATION_RETURN,
    POINTER_HIT_RESCAN,
    POINTER_HIT_INFORMATION,
    POINTER_HIT_OPEN_CONTROLS,
    POINTER_HIT_FIRMWARE_RETURN
} PointerHitKind;

typedef struct {
    PointerHitKind kind;
    UINTN index;
} PointerHit;

static BOOLEAN pointer_text_cell(const BootManager *manager,
                                 UINTN *column_out, UINTN *row_out) {
    UINT32 surface_width, surface_height;
    UINT64 column_product, row_product;
    if (manager == 0 || column_out == 0 || row_out == 0 ||
        manager->pointer_text_columns == 0 || manager->pointer_text_rows == 0)
        return 0;
    surface_width = pointer_surface_width(manager);
    surface_height = pointer_surface_height(manager);
    if (surface_width == 0 || surface_height == 0 ||
        manager->pointer_text_columns > UINT64_MAX / surface_width ||
        manager->pointer_text_rows > UINT64_MAX / surface_height)
        return 0;
    column_product = (UINT64)manager->pointer_x * manager->pointer_text_columns;
    row_product = (UINT64)manager->pointer_y * manager->pointer_text_rows;
    *column_out = (UINTN)(column_product / surface_width);
    *row_out = (UINTN)(row_product / surface_height);
    if (*column_out >= manager->pointer_text_columns)
        *column_out = manager->pointer_text_columns - 1;
    if (*row_out >= manager->pointer_text_rows)
        *row_out = manager->pointer_text_rows - 1;
    return 1;
}

static PointerHit pointer_hit_test_text(const BootManager *manager) {
    PointerHit hit = {POINTER_HIT_NONE, 0};
    UINTN column, row;
    if (!pointer_text_cell(manager, &column, &row)) return hit;
    if ((manager->ui_mode == UI_MODE_BOOT_MENU ||
         manager->ui_mode == UI_MODE_SYSTEM_CONTROLS ||
         manager->ui_mode == UI_MODE_ENROLLMENT_LIST) &&
        column < manager->pointer_text_columns) {
        for (UINTN i = 0; i < manager->pointer_text_item_count; i++) {
            if (row != manager->pointer_text_item_rows[i]) continue;
            hit.index = manager->pointer_text_item_first_index + i;
            hit.kind = manager->ui_mode == UI_MODE_BOOT_MENU
                ? POINTER_HIT_BOOT_TARGET
                : manager->ui_mode == UI_MODE_SYSTEM_CONTROLS
                    ? POINTER_HIT_CONTROL : POINTER_HIT_ENROLLMENT_SET;
            return hit;
        }
    }
    if (manager->ui_mode == UI_MODE_ENROLLMENT_LIST) {
        if (row == manager->pointer_text_action_rows[1] &&
            column >= manager->pointer_text_action_starts[1] &&
            column < manager->pointer_text_action_ends[1])
            hit.kind = POINTER_HIT_ENROLLMENT_NAME_PREVIOUS;
        else if (row == manager->pointer_text_action_rows[2] &&
                 column >= manager->pointer_text_action_starts[2] &&
                 column < manager->pointer_text_action_ends[2])
            hit.kind = POINTER_HIT_ENROLLMENT_NAME_NEXT;
        else if (row == manager->pointer_text_action_rows[0] &&
                 column >= manager->pointer_text_action_starts[0] &&
                 column < manager->pointer_text_action_ends[0])
            hit.kind = POINTER_HIT_CANCEL;
        return hit;
    }
    if (manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM) {
        if (row == manager->pointer_text_action_rows[2] &&
            column >= manager->pointer_text_action_starts[2] &&
            column < manager->pointer_text_action_ends[2])
            hit.kind = POINTER_HIT_ENROLLMENT_NAME_PREVIOUS;
        else if (row == manager->pointer_text_action_rows[3] &&
                 column >= manager->pointer_text_action_starts[3] &&
                 column < manager->pointer_text_action_ends[3])
            hit.kind = POINTER_HIT_ENROLLMENT_NAME_NEXT;
        else if (manager->pointer_text_action_rows[0] == row &&
                 column >= manager->pointer_text_action_starts[0] &&
                 column < manager->pointer_text_action_ends[0])
            hit.kind = POINTER_HIT_CONFIRM;
        else if (manager->pointer_text_action_rows[1] == row &&
                 column >= manager->pointer_text_action_starts[1] &&
                 column < manager->pointer_text_action_ends[1])
            hit.kind = POINTER_HIT_CANCEL;
        return hit;
    }
    if (manager->ui_mode == UI_MODE_CONFIRM_RESTART ||
        manager->ui_mode == UI_MODE_CONFIRM_SHUTDOWN) {
        if (manager->pointer_text_action_rows[0] == row &&
            column >= manager->pointer_text_action_starts[0] &&
            column < manager->pointer_text_action_ends[0])
            hit.kind = POINTER_HIT_CONFIRM;
        else if (manager->pointer_text_action_rows[1] == row &&
                 column >= manager->pointer_text_action_starts[1] &&
                 column < manager->pointer_text_action_ends[1])
            hit.kind = POINTER_HIT_CANCEL;
        return hit;
    }
    if (manager->ui_mode == UI_MODE_BOOT_MENU) {
        static const PointerHitKind footer_actions[4] = {
            POINTER_HIT_RESCAN, POINTER_HIT_INFORMATION,
            POINTER_HIT_OPEN_CONTROLS, POINTER_HIT_FIRMWARE_RETURN
        };
        for (UINTN i = 0; i < 4; i++)
            if (row == manager->pointer_text_action_rows[i] &&
                column >= manager->pointer_text_action_starts[i] &&
                column < manager->pointer_text_action_ends[i]) {
                hit.kind = footer_actions[i];
                return hit;
            }
    } else if (row == manager->pointer_text_action_rows[0] &&
               column >= manager->pointer_text_action_starts[0] &&
               column < manager->pointer_text_action_ends[0]) {
        switch (manager->ui_mode) {
        case UI_MODE_SYSTEM_CONTROLS:
            hit.kind = POINTER_HIT_FIRMWARE_RETURN;
            break;
        case UI_MODE_ENROLLMENT_LIST:
            hit.kind = POINTER_HIT_CANCEL;
            break;
        case UI_MODE_ENROLLMENT_RESULT:
            hit.kind = POINTER_HIT_ENROLLMENT_RETURN;
            break;
        case UI_MODE_TARGET_INFORMATION:
            hit.kind = POINTER_HIT_INFORMATION_RETURN;
            break;
        default:
            break;
        }
    }
    return hit;
}

static PointerHit pointer_hit_test(const BootManager *manager,
                                   UINT32 x, UINT32 y) {
    PointerHit hit = {POINTER_HIT_NONE, 0};
    if (manager->ui_mode == UI_MODE_BOOT_MENU && manager->registry.count != 0 &&
        x >= 64 && x < 754 && y >= 236 && y < 236 + BOOT_VISIBLE_TARGETS * 56) {
        UINTN row = (y - 236) / 56;
        UINTN index = manager->view_start + row;
        if ((y - 236) % 56 < 48 && index < manager->registry.count &&
            row < BOOT_VISIBLE_TARGETS) {
            hit.kind = POINTER_HIT_BOOT_TARGET;
            hit.index = index;
        }
    } else if (manager->ui_mode == UI_MODE_BOOT_MENU &&
               y >= 632 && y < 658) {
        if (x >= 400 && x < 496) hit.kind = POINTER_HIT_RESCAN;
        else if (x >= 532 && x < 640) hit.kind = POINTER_HIT_INFORMATION;
        else if (x >= 676 && x < 796) hit.kind = POINTER_HIT_OPEN_CONTROLS;
        else if (x >= 832 && x < 976) hit.kind = POINTER_HIT_FIRMWARE_RETURN;
    } else if (manager->ui_mode == UI_MODE_SYSTEM_CONTROLS &&
               x >= 64 && x < 754 && y >= 244 && y < 244 + 4 * 72) {
        UINTN row = (y - 244) / 72;
        if (row < 4 && (y - 244) % 72 < 58) {
            hit.kind = POINTER_HIT_CONTROL;
            hit.index = row;
        }
    } else if (manager->ui_mode == UI_MODE_SYSTEM_CONTROLS &&
               x >= 64 && x < 754 && y >= 632 && y < 658) {
        hit.kind = POINTER_HIT_FIRMWARE_RETURN;
    } else if (manager->ui_mode == UI_MODE_ENROLLMENT_LIST &&
               manager->enrollment.key_set_count != 0 && x >= 64 && x < 754 &&
               y >= 356 && y < 476) {
        UINTN shown = manager->enrollment.key_set_count < 4
            ? manager->enrollment.key_set_count : 4;
        UINTN first = manager->enrollment.selected_key_set >= shown
            ? manager->enrollment.selected_key_set - shown + 1 : 0;
        UINTN row = (y - 356) / 30;
        if (row < shown && (y - 356) % 30 < 20) {
            hit.kind = POINTER_HIT_ENROLLMENT_SET;
            hit.index = first + row;
        }
    } else if ((manager->ui_mode == UI_MODE_ENROLLMENT_LIST ||
                manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM) &&
               manager->enrollment.key_set_count != 0 &&
               x >= 808 && x < 1166 &&
               y >= (manager->ui_mode == UI_MODE_ENROLLMENT_LIST ? 472 : 528) &&
               y < (manager->ui_mode == UI_MODE_ENROLLMENT_LIST ? 500 : 556)) {
        UINTN name_length = 0;
        const CHAR16 *name = secure_boot_enrollment_key_set_name(
            &manager->enrollment, manager->enrollment.selected_key_set,
            &name_length);
        if (x < 982 && manager->enrollment.selected_name_page_offset != 0)
            hit.kind = POINTER_HIT_ENROLLMENT_NAME_PREVIOUS;
        else if (x >= 992 && name != 0 &&
                 manager->enrollment.selected_name_page_offset <= name_length &&
                 name_length - manager->enrollment.selected_name_page_offset >
                    SECURE_BOOT_ENROLL_NAME_PAGE_UNITS)
            hit.kind = POINTER_HIT_ENROLLMENT_NAME_NEXT;
    } else if (manager->ui_mode == UI_MODE_ENROLLMENT_LIST &&
               x >= 64 && x < 754 && y >= 632 && y < 658) {
        hit.kind = POINTER_HIT_CANCEL;
    } else if (manager->ui_mode == UI_MODE_CONFIRM_RESTART ||
               manager->ui_mode == UI_MODE_CONFIRM_SHUTDOWN) {
        if (y >= 420 && y < 462 && x >= 82 && x < 246)
            hit.kind = POINTER_HIT_CONFIRM;
        else if (y >= 420 && y < 462 && x >= 258 && x < 608)
            hit.kind = POINTER_HIT_CANCEL;
    } else if (manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM) {
        if (y >= 478 && y < 506 && x >= 80 && x < 356)
            hit.kind = POINTER_HIT_CONFIRM;
        else if (y >= 478 && y < 506 && x >= 358 && x < 748)
            hit.kind = POINTER_HIT_CANCEL;
    } else if (manager->ui_mode == UI_MODE_ENROLLMENT_RESULT &&
               y >= 452 && y < 482 && x >= 80 && x < 748) {
        hit.kind = POINTER_HIT_ENROLLMENT_RETURN;
    } else if (manager->ui_mode == UI_MODE_TARGET_INFORMATION &&
               y >= 628 && x >= 64 && x < 754) {
        hit.kind = POINTER_HIT_INFORMATION_RETURN;
    }
    return hit;
}

static void pointer_add_dirty(PointerDirtyRegion *regions, UINTN *count,
                              UINT32 x, UINT32 y, UINT32 width, UINT32 height) {
    if (regions == 0 || count == 0 || width == 0 || height == 0 || *count >= 4)
        return;
    regions[*count] = (PointerDirtyRegion){x, y, width, height};
    (*count)++;
}

static BOOLEAN pointer_dirty_covers(const BootManager *manager,
                                    const PointerDirtyRegion *regions, UINTN count,
                                    UINT32 x, UINT32 y, UINT32 width, UINT32 height) {
    for (UINTN i = 0; i < count; i++) {
        UINT32 region_x = px(regions[i].x, offset_x);
        UINT32 region_y = px(regions[i].y, offset_y);
        UINT32 region_width = extent(regions[i].width);
        UINT32 region_height = extent(regions[i].height);
        if (region_x < manager->width && region_y < manager->height) {
            if (region_width > manager->width - region_x)
                region_width = manager->width - region_x;
            if (region_height > manager->height - region_y)
                region_height = manager->height - region_y;
            if (region_x <= x && region_y <= y &&
                region_width >= width && region_height >= height &&
                x - region_x <= region_width - width &&
                y - region_y <= region_height - height)
                return 1;
        }
    }
    return 0;
}

static BOOLEAN pointer_present_dirty(BootManager *manager,
                                     const PointerDirtyRegion *regions, UINTN count,
                                     BOOLEAN old_cursor_drawn, UINT32 old_cursor_x,
                                     UINT32 old_cursor_y, UINT32 old_cursor_width,
                                     UINT32 old_cursor_height) {
    pointer_cursor_paint(manager);
    for (UINTN i = 0; i < count; i++) {
        if (!present_region(manager, px(regions[i].x, offset_x),
                            px(regions[i].y, offset_y),
                            extent(regions[i].width), extent(regions[i].height)))
            return 0;
    }
    if (old_cursor_drawn && old_cursor_width != 0 && old_cursor_height != 0 &&
        !pointer_dirty_covers(manager, regions, count, old_cursor_x, old_cursor_y,
                              old_cursor_width, old_cursor_height) &&
        !present_region(manager, old_cursor_x, old_cursor_y,
                        old_cursor_width, old_cursor_height))
        return 0;
    if (manager->pointer_cursor_drawn &&
        !pointer_dirty_covers(manager, regions, count, manager->pointer_x,
                              manager->pointer_y,
                              manager->pointer_cursor_drawn_width,
                              manager->pointer_cursor_drawn_height) &&
        !present_region(manager, manager->pointer_x, manager->pointer_y,
                        manager->pointer_cursor_drawn_width,
                        manager->pointer_cursor_drawn_height))
        return 0;
    return 1;
}

static void pointer_draw_focus_change(BootManager *manager,
                                      UINTN old_target, UINTN old_control,
                                      UINTN old_key_set, UINT8 old_action,
                                      BOOLEAN old_cursor_drawn, UINT32 old_cursor_x,
                                      UINT32 old_cursor_y, UINT32 old_cursor_width,
                                      UINT32 old_cursor_height) {
    PointerDirtyRegion regions[4];
    UINTN count = 0;
    BOOLEAN selection_changed = 0;
    BOOLEAN needs_update = old_action != manager->pointer_hover_action ||
        (manager->ui_mode == UI_MODE_BOOT_MENU && old_target != manager->selected) ||
        (manager->ui_mode == UI_MODE_SYSTEM_CONTROLS &&
         old_control != manager->system_control_selected) ||
        (manager->ui_mode == UI_MODE_ENROLLMENT_LIST &&
         old_key_set != manager->enrollment.selected_key_set);
    if (manager->ui_mode == UI_MODE_TARGET_INFORMATION) {
        if (needs_update) (void)ui_draw_text(manager);
        else pointer_cursor_paint(manager);
        return;
    }
    if (!manager->graphics_active) {
        if (needs_update) (void)ui_draw_text(manager);
        else pointer_cursor_paint(manager);
        return;
    }
    manager->ui_graphics_status = EFI_SUCCESS;
    draw_ok = 1;
    if (manager->ui_mode == UI_MODE_BOOT_MENU && old_target != manager->selected) {
        if (old_target < manager->registry.count && old_target >= manager->view_start &&
            old_target - manager->view_start < BOOT_VISIBLE_TARGETS) {
            UINT32 y = 236 + (UINT32)(old_target - manager->view_start) * 56;
            draw_boot_target_row(manager, old_target);
            pointer_add_dirty(regions, &count, 64, y, 690, 48);
        }
        if (manager->selected < manager->registry.count &&
            manager->selected >= manager->view_start &&
            manager->selected - manager->view_start < BOOT_VISIBLE_TARGETS) {
            UINT32 y = 236 + (UINT32)(manager->selected - manager->view_start) * 56;
            draw_boot_target_row(manager, manager->selected);
            pointer_add_dirty(regions, &count, 64, y, 690, 48);
        }
        draw_detail(manager);
        pointer_add_dirty(regions, &count, 790, 236, 422, 346);
        selection_changed = 1;
    } else if (manager->ui_mode == UI_MODE_SYSTEM_CONTROLS &&
               old_control != manager->system_control_selected) {
        if (old_control < 4) {
            draw_control_row(manager, old_control);
            pointer_add_dirty(regions, &count, 64, 244 + (UINT32)old_control * 72,
                              690, 58);
        }
        if (manager->system_control_selected < 4) {
            draw_control_row(manager, manager->system_control_selected);
            pointer_add_dirty(regions, &count,
                              64,
                              244 + (UINT32)manager->system_control_selected * 72,
                              690, 58);
        }
        draw_detail(manager);
        pointer_add_dirty(regions, &count, 790, 236, 422, 346);
        selection_changed = 1;
    } else if (manager->ui_mode == UI_MODE_ENROLLMENT_LIST &&
               old_key_set != manager->enrollment.selected_key_set) {
        draw_entry_list(manager);
        draw_detail(manager);
        pointer_add_dirty(regions, &count, 64, 244, 690, 260);
        pointer_add_dirty(regions, &count, 790, 236, 422, 346);
        selection_changed = 1;
    }
    if (old_action != manager->pointer_hover_action &&
        (manager->ui_mode == UI_MODE_CONFIRM_RESTART ||
         manager->ui_mode == UI_MODE_CONFIRM_SHUTDOWN ||
         (manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM &&
          ((old_action >= 1 && old_action <= 2) ||
           (manager->pointer_hover_action >= 1 &&
            manager->pointer_hover_action <= 2))))) {
        draw_entry_list(manager);
        pointer_add_dirty(regions, &count, 64, 244, 690,
            manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM ? 276 : 260);
        selection_changed = 1;
    }
    if (old_action != manager->pointer_hover_action &&
        (manager->ui_mode == UI_MODE_ENROLLMENT_LIST ||
         manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM) &&
        ((old_action >= 9 && old_action <= 10) ||
         (manager->pointer_hover_action >= 9 &&
          manager->pointer_hover_action <= 10))) {
        draw_detail(manager);
        pointer_add_dirty(regions, &count, 790, 236, 422, 346);
        selection_changed = 1;
    }
    if (old_action != manager->pointer_hover_action &&
        manager->ui_mode == UI_MODE_BOOT_MENU &&
        ((old_action >= 5 && old_action <= 8) ||
         (manager->pointer_hover_action >= 5 &&
          manager->pointer_hover_action <= 8))) {
        draw_boot_footer(manager);
        pointer_add_dirty(regions, &count, 64, 630, 920, 28);
        selection_changed = 1;
    }
    if (!manager->graphics_active) {
        if (selection_changed) (void)ui_draw_text(manager);
        return;
    }
    if (!selection_changed && count == 0) {
        if (pointer_present_dirty(manager, regions, count,
                                  old_cursor_drawn, old_cursor_x, old_cursor_y,
                                  old_cursor_width, old_cursor_height))
            return;
    } else if (draw_ok && pointer_present_dirty(manager, regions, count,
                                                 old_cursor_drawn, old_cursor_x,
                                                 old_cursor_y, old_cursor_width,
                                                 old_cursor_height)) {
        return;
    }
    pointer_cursor_restore(manager);
    pointer_disable_graphics(manager);
    ui_set_diagnostic(manager,
        "GRAPHICS POINTER UPDATE FAILED; KEYBOARD INPUT REMAINS AVAILABLE",
        LAUNCH_OPERATION_NONE,
        manager->ui_graphics_status == EFI_SUCCESS
            ? EFI_DEVICE_ERROR : manager->ui_graphics_status, 1);
    (void)ui_draw_text(manager);
}

static void pointer_set_hover(BootManager *manager, PointerHit hit) {
    manager->pointer_hover_action = 0;
    switch (hit.kind) {
    case POINTER_HIT_BOOT_TARGET:
        manager->selected = hit.index;
        break;
    case POINTER_HIT_CONTROL:
        manager->system_control_selected = hit.index;
        break;
    case POINTER_HIT_ENROLLMENT_SET:
        (void)secure_boot_enrollment_select_key_set(
            &manager->enrollment, hit.index);
        break;
    case POINTER_HIT_ENROLLMENT_NAME_PREVIOUS:
        manager->pointer_hover_action = 9;
        break;
    case POINTER_HIT_ENROLLMENT_NAME_NEXT:
        manager->pointer_hover_action = 10;
        break;
    case POINTER_HIT_CONFIRM:
        manager->pointer_hover_action = 1;
        break;
    case POINTER_HIT_CANCEL:
        manager->pointer_hover_action = 2;
        break;
    case POINTER_HIT_ENROLLMENT_RETURN:
        manager->pointer_hover_action = 4;
        break;
    case POINTER_HIT_INFORMATION_RETURN:
        manager->pointer_hover_action = 3;
        break;
    case POINTER_HIT_RESCAN:
        manager->pointer_hover_action = 6;
        break;
    case POINTER_HIT_INFORMATION:
        manager->pointer_hover_action = 7;
        break;
    case POINTER_HIT_OPEN_CONTROLS:
        manager->pointer_hover_action = 5;
        break;
    case POINTER_HIT_FIRMWARE_RETURN:
        manager->pointer_hover_action = 8;
        break;
    default:
        break;
    }
}

static EFI_INPUT_KEY pointer_activation_key(PointerHit hit) {
    EFI_INPUT_KEY key = {0};
    switch (hit.kind) {
    case POINTER_HIT_BOOT_TARGET:
    case POINTER_HIT_CONTROL:
    case POINTER_HIT_ENROLLMENT_SET:
    case POINTER_HIT_ENROLLMENT_RETURN:
        key.UnicodeChar = '\r';
        break;
    case POINTER_HIT_ENROLLMENT_NAME_PREVIOUS:
        key.UnicodeChar = '[';
        break;
    case POINTER_HIT_ENROLLMENT_NAME_NEXT:
        key.UnicodeChar = ']';
        break;
    case POINTER_HIT_CONFIRM:
        key.UnicodeChar = 'y';
        break;
    case POINTER_HIT_CANCEL:
        key.UnicodeChar = 'n';
        break;
    case POINTER_HIT_INFORMATION_RETURN:
        key.UnicodeChar = 'i';
        break;
    case POINTER_HIT_RESCAN:
        key.UnicodeChar = 'r';
        break;
    case POINTER_HIT_INFORMATION:
        key.UnicodeChar = 'i';
        break;
    case POINTER_HIT_OPEN_CONTROLS:
        key.UnicodeChar = 's';
        break;
    case POINTER_HIT_FIRMWARE_RETURN:
        key.ScanCode = EFI_SCAN_ESC;
        break;
    default:
        break;
    }
    return key;
}

static void pointer_report_failure(BootManager *manager, EFI_STATUS status) {
    if (manager->pointer_failure_status == EFI_SUCCESS)
        manager->pointer_failure_status = status;
    ui_set_diagnostic(manager,
        "POINTER INPUT FAILED; KEYBOARD INPUT REMAINS AVAILABLE",
        LAUNCH_OPERATION_NONE, status, 1);
}

static void pointer_disable_device(BootManager *manager, BOOLEAN absolute,
                                   EFI_STATUS status) {
    if (absolute) manager->absolute_pointer_enabled = 0;
    else manager->simple_pointer_enabled = 0;
    pointer_report_failure(manager, status);
    if (!manager->simple_pointer_enabled && !manager->absolute_pointer_enabled) {
        manager->pointer_hover_action = 0;
        pointer_cursor_hide(manager);
    }
}

void ui_pointer_initialize(BootManager *manager) {
    EFI_STATUS status;
    void *interface = 0;
    if (manager == 0 || manager->pointer_initialized) return;
    manager->pointer_initialized = 1;
    if (manager->system_table == 0 || manager->system_table->BootServices == 0 ||
        manager->system_table->BootServices->LocateProtocol == 0) {
        manager->pointer_failure_status = EFI_UNSUPPORTED;
        goto done;
    }
    status = manager->system_table->BootServices->LocateProtocol(
        &simple_pointer_guid, 0, &interface);
    if (status == EFI_SUCCESS && interface != 0) {
        manager->simple_pointer = interface;
        manager->simple_pointer_enabled = manager->simple_pointer->GetState != 0 &&
            manager->simple_pointer->WaitForInput != 0 &&
            manager->simple_pointer->Mode != 0;
        if (!manager->simple_pointer_enabled &&
            manager->pointer_failure_status == EFI_SUCCESS)
            manager->pointer_failure_status = EFI_UNSUPPORTED;
    } else if (status != EFI_NOT_FOUND && manager->pointer_failure_status == EFI_SUCCESS) {
        manager->pointer_failure_status = status == EFI_SUCCESS
            ? EFI_DEVICE_ERROR : status;
    }

    interface = 0;
    status = manager->system_table->BootServices->LocateProtocol(
        &absolute_pointer_guid, 0, &interface);
    if (status == EFI_SUCCESS && interface != 0) {
        manager->absolute_pointer = interface;
        manager->absolute_pointer_enabled = manager->absolute_pointer->GetState != 0 &&
            manager->absolute_pointer->WaitForInput != 0 &&
            manager->absolute_pointer->Mode != 0;
        if (!manager->absolute_pointer_enabled &&
            manager->pointer_failure_status == EFI_SUCCESS)
            manager->pointer_failure_status = EFI_UNSUPPORTED;
    } else if (status != EFI_NOT_FOUND && manager->pointer_failure_status == EFI_SUCCESS) {
        manager->pointer_failure_status = status == EFI_SUCCESS
            ? EFI_DEVICE_ERROR : status;
    }

    if (manager->simple_pointer_enabled || manager->absolute_pointer_enabled) {
        manager->pointer_position_valid = 1;
        manager->pointer_x_q8 = (UINT64)(pointer_surface_width(manager) / 2) * 256;
        manager->pointer_y_q8 = (UINT64)(pointer_surface_height(manager) / 2) * 256;
        manager->pointer_x = (UINT32)(manager->pointer_x_q8 >> 8);
        manager->pointer_y = (UINT32)(manager->pointer_y_q8 >> 8);
    }
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *output = manager->system_table->ConOut;
    UINTN columns = 0, rows = 0;
    if (output != 0 && output->Mode != 0 && output->QueryMode != 0 &&
        output->QueryMode(output, output->Mode->Mode, &columns, &rows) == EFI_SUCCESS &&
        columns != 0 && rows != 0) {
        manager->pointer_text_columns = columns;
        manager->pointer_text_rows = rows;
    }
done:
    if (manager->pointer_failure_status != EFI_SUCCESS)
        ui_set_diagnostic(manager,
            "POINTER INPUT PARTIALLY UNAVAILABLE; KEYBOARD INPUT REMAINS AVAILABLE",
            LAUNCH_OPERATION_NONE, manager->pointer_failure_status, 1);
}

void ui_pointer_disable(BootManager *manager, EFI_STATUS status) {
    if (manager == 0) return;
    manager->simple_pointer_enabled = 0;
    manager->absolute_pointer_enabled = 0;
    manager->pointer_hover_action = 0;
    pointer_cursor_hide(manager);
    if (status != EFI_SUCCESS && manager->pointer_failure_status == EFI_SUCCESS)
        manager->pointer_failure_status = status;
}

EFI_STATUS ui_pointer_read(BootManager *manager, BOOLEAN absolute,
                           EFI_INPUT_KEY *activation_key, BOOLEAN *key_available) {
    EFI_STATUS status;
    BOOLEAN clicked = 0;
    INT32 movement_z = 0;
    UINT64 old_target, old_control, old_key_set;
    UINT8 old_action;
    BOOLEAN old_cursor_drawn;
    UINT32 old_cursor_x, old_cursor_y, old_cursor_width, old_cursor_height;
    UINT32 old_pointer_x, old_pointer_y, logical_x = 0, logical_y = 0;
    EFI_ABSOLUTE_POINTER_STATE absolute_state = {0};
    EFI_ABSOLUTE_POINTER_MODE *absolute_mode = 0;
    BOOLEAN absolute_supports_x = 0, absolute_supports_y = 0;
    EFI_SIMPLE_POINTER_STATE simple_state = {0};
    EFI_SIMPLE_POINTER_MODE *simple_mode = 0;
    INT64 delta_x = 0, delta_y = 0;
    PointerHit hit = {POINTER_HIT_NONE, 0};
    if (activation_key != 0) *activation_key = (EFI_INPUT_KEY){0};
    if (key_available != 0) *key_available = 0;
    if (manager == 0 || activation_key == 0 || key_available == 0)
        return EFI_INVALID_PARAMETER;
    if (pointer_text_view(manager) &&
        (manager->pointer_text_columns == 0 || manager->pointer_text_rows == 0)) {
        status = EFI_UNSUPPORTED;
        pointer_disable_device(manager, absolute, status);
        return status;
    }
    if (absolute) {
        if (!manager->absolute_pointer_enabled || manager->absolute_pointer == 0)
            return EFI_NOT_FOUND;
        absolute_mode = manager->absolute_pointer->Mode;
        if (absolute_mode == 0 || manager->absolute_pointer->GetState == 0) {
            status = EFI_UNSUPPORTED;
            pointer_disable_device(manager, 1, status);
            return status;
        }
        status = manager->absolute_pointer->GetState(
            manager->absolute_pointer, &absolute_state);
        if (status == EFI_NOT_READY) return status;
        if (status != EFI_SUCCESS) {
            pointer_disable_device(manager, 1, status);
            return status;
        }
        absolute_supports_x = absolute_mode->AbsoluteMinX != 0 ||
            absolute_mode->AbsoluteMaxX != 0;
        absolute_supports_y = absolute_mode->AbsoluteMinY != 0 ||
            absolute_mode->AbsoluteMaxY != 0;
        if ((absolute_supports_x &&
             absolute_mode->AbsoluteMaxX <= absolute_mode->AbsoluteMinX) ||
            (absolute_supports_y &&
             absolute_mode->AbsoluteMaxY <= absolute_mode->AbsoluteMinY)) {
            pointer_disable_device(manager, 1, EFI_COMPROMISED_DATA);
            return EFI_COMPROMISED_DATA;
        }
        if (!absolute_supports_x && !absolute_supports_y) {
            pointer_disable_device(manager, 1, EFI_UNSUPPORTED);
            return EFI_UNSUPPORTED;
        }
        /* An unsampled button baseline is released; the first press is an edge. */
        BOOLEAN touch_active =
            (absolute_state.ActiveButtons & EFI_ABSP_TouchActive) != 0;
        clicked = touch_active &&
            (!manager->absolute_pointer_button_state_valid ||
             !manager->absolute_pointer_touch_active);
        manager->absolute_pointer_touch_active = touch_active;
        manager->absolute_pointer_button_state_valid = 1;
    } else {
        if (!manager->simple_pointer_enabled || manager->simple_pointer == 0)
            return EFI_NOT_FOUND;
        simple_mode = manager->simple_pointer->Mode;
        if (simple_mode == 0 || manager->simple_pointer->GetState == 0) {
            status = EFI_UNSUPPORTED;
            pointer_disable_device(manager, 0, status);
            return status;
        }
        status = manager->simple_pointer->GetState(
            manager->simple_pointer, &simple_state);
        if (status == EFI_NOT_READY) return status;
        if (status != EFI_SUCCESS) {
            pointer_disable_device(manager, 0, status);
            return status;
        }
        status = pointer_relative_axis_delta(simple_state.RelativeMovementX,
            simple_mode->ResolutionX, pointer_surface_width(manager),
            &manager->pointer_relative_resolution_x,
            &manager->pointer_relative_surface_width,
            &manager->pointer_relative_remainder_x,
            &manager->pointer_relative_remainder_negative_x, &delta_x);
        if (status == EFI_SUCCESS)
            status = pointer_relative_axis_delta(simple_state.RelativeMovementY,
                simple_mode->ResolutionY, pointer_surface_height(manager),
                &manager->pointer_relative_resolution_y,
                &manager->pointer_relative_surface_height,
                &manager->pointer_relative_remainder_y,
                &manager->pointer_relative_remainder_negative_y, &delta_y);
        if (status != EFI_SUCCESS) {
            pointer_disable_device(manager, 0, status);
            return status;
        }
        BOOLEAN left_down = simple_mode->LeftButton && simple_state.LeftButton;
        clicked = left_down &&
            (!manager->simple_pointer_button_state_valid ||
             !manager->simple_pointer_left_down);
        manager->simple_pointer_left_down = left_down;
        manager->simple_pointer_button_state_valid = 1;
        movement_z = simple_mode->ResolutionZ != 0
            ? simple_state.RelativeMovementZ : 0;
    }

    /* Restore the old cursor while its saved position still identifies its pixels. */
    old_target = manager->selected;
    old_control = manager->system_control_selected;
    old_key_set = manager->enrollment.selected_key_set;
    old_action = manager->pointer_hover_action;
    old_cursor_drawn = manager->pointer_cursor_drawn;
    old_cursor_x = manager->pointer_x;
    old_cursor_y = manager->pointer_y;
    old_cursor_width = manager->pointer_cursor_drawn_width;
    old_cursor_height = manager->pointer_cursor_drawn_height;
    old_pointer_x = manager->pointer_x;
    old_pointer_y = manager->pointer_y;
    pointer_cursor_restore(manager);
    if (absolute) {
        if (absolute_supports_x)
            manager->pointer_x_q8 =
                (UINT64)pointer_map_absolute(absolute_state.CurrentX,
                    absolute_mode->AbsoluteMinX, absolute_mode->AbsoluteMaxX,
                    pointer_surface_width(manager)) * 256;
        if (absolute_supports_y)
            manager->pointer_y_q8 =
                (UINT64)pointer_map_absolute(absolute_state.CurrentY,
                    absolute_mode->AbsoluteMinY, absolute_mode->AbsoluteMaxY,
                    pointer_surface_height(manager)) * 256;
        manager->pointer_position_valid = 1;
    } else {
        manager->pointer_x_q8 = pointer_clamp_q8(manager->pointer_x_q8,
                                                 pointer_surface_width(manager));
        manager->pointer_y_q8 = pointer_clamp_q8(manager->pointer_y_q8,
                                                 pointer_surface_height(manager));
        pointer_apply_axis(&manager->pointer_x_q8,
                           pointer_surface_width(manager), delta_x);
        pointer_apply_axis(&manager->pointer_y_q8,
                           pointer_surface_height(manager), delta_y);
        manager->pointer_position_valid = 1;
    }
    manager->pointer_x = (UINT32)(manager->pointer_x_q8 >> 8);
    manager->pointer_y = (UINT32)(manager->pointer_y_q8 >> 8);
    if (pointer_text_view(manager)) {
        hit = pointer_hit_test_text(manager);
        pointer_set_hover(manager, hit);
    } else if (pointer_logical_position(manager, &logical_x, &logical_y)) {
        hit = pointer_hit_test(manager, logical_x, logical_y);
        pointer_set_hover(manager, hit);
    } else {
        manager->pointer_hover_action = 0;
    }
    if (old_pointer_x != manager->pointer_x || old_pointer_y != manager->pointer_y ||
        old_target != manager->selected || old_control != manager->system_control_selected ||
        old_key_set != manager->enrollment.selected_key_set ||
        old_action != manager->pointer_hover_action) {
        pointer_draw_focus_change(manager, old_target, old_control, old_key_set,
            old_action, old_cursor_drawn, old_cursor_x, old_cursor_y,
            old_cursor_width, old_cursor_height);
    } else {
        /* Refresh the visible pointer after sampling its current state. */
        pointer_cursor_paint(manager);
    }
    if (clicked) {
        *activation_key = pointer_activation_key(hit);
        *key_available = activation_key->UnicodeChar != 0 ||
            activation_key->ScanCode != 0;
    } else if (!absolute && movement_z != 0) {
        activation_key->ScanCode = movement_z > 0 ? EFI_SCAN_UP : EFI_SCAN_DOWN;
        *key_available = 1;
    }
    return EFI_SUCCESS;
}

typedef struct {
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *protocol;
    EFI_STATUS status;
} TextOutputState;

static void pointer_text_reset_layout(BootManager *manager) {
    if (manager == 0) return;
    manager->pointer_text_item_count = 0;
    manager->pointer_text_item_first_index = 0;
    for (UINTN i = 0; i < BOOT_VISIBLE_TARGETS; i++)
        manager->pointer_text_item_rows[i] = POINTER_TEXT_NONE;
    for (UINTN i = 0; i < 4; i++) {
        manager->pointer_text_action_rows[i] = POINTER_TEXT_NONE;
        manager->pointer_text_action_starts[i] = 0;
        manager->pointer_text_action_ends[i] = 0;
    }
}

static void pointer_text_record_item(BootManager *manager, TextOutputState *out,
                                     UINTN first_index) {
    EFI_SIMPLE_TEXT_OUTPUT_MODE *mode;
    if (manager == 0 || out == 0 || out->protocol == 0 ||
        manager->pointer_text_item_count >= BOOT_VISIBLE_TARGETS)
        return;
    mode = out->protocol->Mode;
    if (mode == 0) return;
    if (manager->pointer_text_item_count == 0)
        manager->pointer_text_item_first_index = first_index;
    manager->pointer_text_item_rows[manager->pointer_text_item_count++] =
        mode->CursorRow;
}

static void pointer_text_action_begin(BootManager *manager, TextOutputState *out,
                                      UINTN action_index) {
    EFI_SIMPLE_TEXT_OUTPUT_MODE *mode;
    if (manager == 0 || out == 0 || out->protocol == 0 || action_index >= 4)
        return;
    mode = out->protocol->Mode;
    if (mode == 0) return;
    manager->pointer_text_action_rows[action_index] = mode->CursorRow;
    manager->pointer_text_action_starts[action_index] = mode->CursorColumn;
    manager->pointer_text_action_ends[action_index] = mode->CursorColumn;
}

static void pointer_text_action_end(BootManager *manager, TextOutputState *out,
                                    UINTN action_index) {
    EFI_SIMPLE_TEXT_OUTPUT_MODE *mode;
    if (manager == 0 || out == 0 || out->protocol == 0 || action_index >= 4 ||
        manager->pointer_text_action_rows[action_index] == POINTER_TEXT_NONE)
        return;
    mode = out->protocol->Mode;
    if (mode == 0) {
        manager->pointer_text_action_rows[action_index] = POINTER_TEXT_NONE;
        return;
    }
    if (mode->CursorRow != manager->pointer_text_action_rows[action_index]) {
        manager->pointer_text_action_rows[action_index] = POINTER_TEXT_NONE;
        return;
    }
    manager->pointer_text_action_ends[action_index] = mode->CursorColumn;
}

static void text_record_status(TextOutputState *out, EFI_STATUS status) {
    if (out != 0 && out->status == EFI_SUCCESS && status != EFI_SUCCESS)
        out->status = status;
}

static void text_emit(TextOutputState *out, CHAR16 *text) {
    EFI_STATUS status;
    if (out == 0 || out->status != EFI_SUCCESS) return;
    if (text == 0 || out->protocol == 0 || out->protocol->OutputString == 0) {
        text_record_status(out, text == 0 ? EFI_INVALID_PARAMETER : EFI_UNSUPPORTED);
        return;
    }
    status = out->protocol->OutputString(out->protocol, text);
    text_record_status(out, status);
}

static void text_output(TextOutputState *out, const char *text) {
    CHAR16 buffer[256];
    UINTN i = 0;
    if (out == 0 || out->status != EFI_SUCCESS) return;
    if (text == 0) {
        text_record_status(out, EFI_INVALID_PARAMETER);
        return;
    }
    while (text[i] != '\0' && i + 1 < sizeof(buffer) / sizeof(buffer[0])) {
        buffer[i] = (UINT8)text[i];
        i++;
    }
    if (i + 1 == sizeof(buffer) / sizeof(buffer[0]) && text[i] != '\0') {
        buffer[i - 3] = '.';
        buffer[i - 2] = '.';
        buffer[i - 1] = '.';
    }
    buffer[i] = 0;
    text_emit(out, buffer);
}

static void text_set_color(TextOutputState *out, UINTN attribute) {
    EFI_STATUS status;
    if (out == 0 || out->status != EFI_SUCCESS) return;
    if (out->protocol == 0 || out->protocol->SetAttribute == 0) {
        text_record_status(out, EFI_UNSUPPORTED);
        return;
    }
    status = out->protocol->SetAttribute(out->protocol, attribute);
    text_record_status(out, status);
}

static void text_decimal(TextOutputState *out, UINTN value) {
    CHAR16 digits[24];
    CHAR16 formatted[24];
    UINTN count = 0;
    if (value == 0) digits[count++] = '0';
    while (value > 0 && count < sizeof(digits) / sizeof(digits[0])) {
        digits[count++] = (CHAR16)('0' + value % 10);
        value /= 10;
    }
    for (UINTN i = 0; i < count; i++) formatted[i] = digits[count - i - 1];
    formatted[count] = 0;
    text_emit(out, formatted);
}

static void text_status(TextOutputState *out, EFI_STATUS status) {
    static const char hex[] = "0123456789ABCDEF";
    CHAR16 value[19] = {'0', 'x'};
    for (UINTN digit = 0; digit < 16; digit++)
        value[17 - digit] = (CHAR16)hex[(status >> (digit * 4)) & 0xF];
    value[18] = 0;
    text_output(out, "UEFI status: ");
    text_emit(out, value);
    text_output(out, "\r\n");
}

static UINTN text_bounded_length(const char *text, UINTN capacity) {
    UINTN length = 0;
    while (length < capacity && text[length] != '\0') length++;
    return length;
}

static void text_output_slice(TextOutputState *out,
                              const char *text, UINTN capacity,
                              UINTN offset, UINTN count) {
    CHAR16 buffer[UI_TEXT_INFORMATION_PAGE_CHARS + 1];
    UINTN length = 0;
    if (out == 0 || out->status != EFI_SUCCESS) return;
    if (text == 0) {
        text_record_status(out, EFI_INVALID_PARAMETER);
        return;
    }
    if (offset >= capacity) return;
    if (count > capacity - offset) count = capacity - offset;
    if (count > UI_TEXT_INFORMATION_PAGE_CHARS)
        count = UI_TEXT_INFORMATION_PAGE_CHARS;
    while (length < count && text[offset + length] != '\0') {
        buffer[length] = (UINT8)text[offset + length];
        length++;
    }
    buffer[length] = 0;
    text_emit(out, buffer);
}

static void text_output_fit(TextOutputState *out, const char *text,
                           UINTN capacity, UINTN columns,
                           const char *suffix, const char *short_marker) {
    UINTN length, available, suffix_length, prefix_length;
    EFI_SIMPLE_TEXT_OUTPUT_MODE *mode;
    if (out == 0 || out->status != EFI_SUCCESS) return;
    if (text == 0 || suffix == 0 || short_marker == 0) {
        text_record_status(out, EFI_INVALID_PARAMETER);
        return;
    }
    length = text_bounded_length(text, capacity);
    mode = out->protocol != 0 ? out->protocol->Mode : 0;
    if (columns == 0 || mode == 0 || mode->CursorColumn >= columns) {
        for (UINTN offset = 0; offset < length;) {
            UINTN count = length - offset;
            if (count > UI_TEXT_INFORMATION_PAGE_CHARS)
                count = UI_TEXT_INFORMATION_PAGE_CHARS;
            text_output_slice(out, text, capacity, offset, count);
            offset += count;
        }
        text_output(out, suffix);
        return;
    }
    available = columns - mode->CursorColumn;
    /* Leave the final cell unused so the next CRLF cannot trigger a wrap scroll. */
    if (available != 0) available--;
    suffix_length = text_bounded_length(suffix, 24);
    if (suffix_length > available) {
        suffix = short_marker;
        suffix_length = text_bounded_length(short_marker, 4);
        if (suffix_length > available) {
            suffix = "";
            suffix_length = 0;
        }
    }
    if (length <= available - suffix_length) {
        prefix_length = length;
    } else {
        prefix_length = available - suffix_length;
        if (prefix_length >= 3) prefix_length -= 3;
    }
    for (UINTN offset = 0; offset < prefix_length;) {
        UINTN count = prefix_length - offset;
        if (count > UI_TEXT_INFORMATION_PAGE_CHARS)
            count = UI_TEXT_INFORMATION_PAGE_CHARS;
        text_output_slice(out, text, capacity, offset, count);
        offset += count;
    }
    if (prefix_length < length && available - prefix_length >= suffix_length + 3)
        text_output(out, "...");
    text_output(out, suffix);
}

static const char *text_information_value(BootManager *manager,
                                         UiInformationField field,
                                         UINTN *capacity) {
    static const char no_target[] = "No boot target is selected.";
    static const char no_feedback[] = "No feedback message is available.";
    static const char no_discovery[] = "No discovery diagnostic is available.";
    const BootTarget *target = manager->selected < manager->registry.count
        ? &manager->registry.entries[manager->selected] : 0;
    if (field == UI_INFORMATION_FEEDBACK) {
        if (manager->feedback[0] != '\0') {
            *capacity = sizeof(manager->feedback);
            return manager->feedback;
        }
        *capacity = sizeof(no_feedback);
        return no_feedback;
    }
    if (field == UI_INFORMATION_DISCOVERY) {
        if (manager->registry.bls_diagnostic_details != 0) {
            *capacity = manager->registry.bls_diagnostic_details_capacity;
            return manager->registry.bls_diagnostic_details;
        }
        if (manager->registry.last_diagnostic[0] != '\0') {
            *capacity = sizeof(manager->registry.last_diagnostic);
            return manager->registry.last_diagnostic;
        }
        *capacity = sizeof(no_discovery);
        return no_discovery;
    }
    if (target == 0) {
        *capacity = sizeof(no_target);
        return no_target;
    }
    switch (field) {
    case UI_INFORMATION_NAME:
        *capacity = target->title.length + 1;
        return boot_target_text(target, target->title);
    case UI_INFORMATION_PATH:
        *capacity = target->path.length + 1;
        return boot_target_text(target, target->path);
    default:
        *capacity = sizeof(no_target);
        return no_target;
    }
}

static const char *text_information_field_name(UiInformationField field) {
    static const char *const names[UI_INFORMATION_FIELD_COUNT] = {
        "Target name", "EFI path", "Feedback and operation status",
        "Discovery diagnostic"
    };
    return (UINTN)field < UI_INFORMATION_FIELD_COUNT ? names[field] : names[0];
}

static BOOLEAN text_draw_bls_duplicate_fallback(
    TextOutputState *out, const BootRegistry *registry, UINTN diagnostic_index) {
    for (const BootBlsDiagnosticBatch *batch = registry->bls_diagnostic_batches;
         batch != 0; batch = batch->next) {
        if (diagnostic_index < batch->first_diagnostic_index) continue;
        UINTN entry_index = diagnostic_index - batch->first_diagnostic_index;
        if (entry_index >= batch->filename_count) continue;
        if (batch->filename_count > batch->filename_capacity ||
            batch->duplicate_key_ids == 0 || batch->filename_storage == 0) {
            text_output(out,
                "Retained duplicate-entry diagnostic metadata is invalid.\r\n");
            return 0;
        }
        const BootBlsDiagnosticEntry *entry = &batch->filenames[entry_index];
        const char *key_name = registry_bls_duplicate_key_name(
            batch->duplicate_key_ids[entry_index]);
        if (key_name == 0 || entry->length == 0 ||
            entry->offset > batch->filename_storage_size ||
            entry->length >= batch->filename_storage_size - entry->offset ||
            batch->filename_storage[entry->offset + entry->length] != '\0') {
            text_output(out,
                "Retained duplicate-entry identity is invalid.\r\n");
            return 0;
        }
        const char *filename = batch->filename_storage + entry->offset;
        text_output(out, "Rejected BLS Type 1 entry.\r\nRepeated singleton key: ");
        text_output(out, key_name);
        text_output(out, "\r\nEntry: ");
        for (UINTN offset = 0; offset < entry->length;) {
            UINTN count = entry->length - offset;
            if (count > UI_TEXT_INFORMATION_PAGE_CHARS)
                count = UI_TEXT_INFORMATION_PAGE_CHARS;
            text_output_slice(out, filename, entry->length, offset, count);
            offset += count;
        }
        text_output(out, "\r\n");
        return 1;
    }
    text_output(out,
        "Retained duplicate-entry diagnostic is unavailable; automatic boot is disabled.\r\n");
    return 0;
}

static void text_draw_target_information(BootManager *manager,
                                         TextOutputState *out) {
    UINTN capacity;
    UINTN length;
    UINTN page_count;
    UINTN base_page_count;
    UINTN fallback_count = 0;
    UINTN offset;
    const char *value;
    BOOLEAN page_count_overflow = 0;
    if ((UINTN)manager->target_information_field >= UI_INFORMATION_FIELD_COUNT)
        manager->target_information_field = UI_INFORMATION_NAME;
    value = text_information_value(manager, manager->target_information_field,
                                   &capacity);
    if (manager->target_information_field == UI_INFORMATION_DISCOVERY &&
        manager->registry.bls_diagnostic_details != 0 &&
        manager->registry.bls_diagnostic_details_length < capacity &&
        manager->registry.bls_diagnostic_details[
            manager->registry.bls_diagnostic_details_length] == '\0')
        length = manager->registry.bls_diagnostic_details_length;
    else
        length = text_bounded_length(value, capacity);
    base_page_count = length == 0 ? 1 :
        length / UI_TEXT_INFORMATION_PAGE_CHARS +
        (length % UI_TEXT_INFORMATION_PAGE_CHARS != 0);
    if (manager->target_information_field == UI_INFORMATION_DISCOVERY)
        fallback_count = manager->registry.bls_diagnostic_fallback_count;
    page_count_overflow = fallback_count > UINTPTR_MAX - base_page_count;
    page_count = page_count_overflow ? base_page_count
                                     : base_page_count + fallback_count;
    if (manager->target_information_page >= page_count)
        manager->target_information_page = page_count - 1;
    manager->target_information_page_count = page_count;
    offset = manager->target_information_page < base_page_count
        ? manager->target_information_page * UI_TEXT_INFORMATION_PAGE_CHARS : 0;

    text_set_color(out, 0x0B);
    text_output(out, "FULL TARGET AND STATUS DETAILS\r\n");
    text_set_color(out, 0x0F);
    if (manager->selected < manager->registry.count) {
        const BootTarget *target = &manager->registry.entries[manager->selected];
        text_output(out, "Selected target ");
        text_decimal(out, manager->selected + 1);
        text_output(out, " of ");
        text_decimal(out, manager->registry.count);
        text_output(out, "  [");
        text_output(out, target_source_name(target->source));
        text_output(out, "] [");
        text_output(out, target_category_name(target->category));
        text_output(out, "]\r\n");
    } else {
        text_output(out, "No selected boot target.\r\n");
    }
    text_output(out, "Field: ");
    text_output(out, text_information_field_name(manager->target_information_field));
    text_output(out, "\r\nPage ");
    text_decimal(out, manager->target_information_page + 1);
    text_output(out, " of ");
    text_decimal(out, page_count);
    text_output(out, "\r\n\r\n");
    text_set_color(out, 0x0F);
    if (manager->target_information_page < base_page_count && length == 0) {
        text_output(out, "(empty)\r\n");
    } else if (manager->target_information_page < base_page_count) {
        text_output_slice(out, value, capacity, offset,
                          length - offset < UI_TEXT_INFORMATION_PAGE_CHARS
                              ? length - offset : UI_TEXT_INFORMATION_PAGE_CHARS);
        text_output(out, "\r\n");
    } else {
        text_draw_bls_duplicate_fallback(
            out, &manager->registry,
            manager->target_information_page - base_page_count);
    }
    if (page_count_overflow) {
        text_set_color(out, 0x0C);
        text_output(out,
            "Discovery diagnostic page count exceeded addressable size; automatic boot is disabled.\r\n");
    }
    if (manager->target_information_field == UI_INFORMATION_DISCOVERY &&
        manager->registry.bls_diagnostic_details_incomplete) {
        text_set_color(out, 0x0C);
        if (manager->registry.bls_diagnostic_details != 0 &&
            manager->registry.last_diagnostic[0] != '\0') {
            text_output(out, "Current diagnostic summary: ");
            text_output(out, manager->registry.last_diagnostic);
            text_output(out, "\r\n");
        } else if (manager->registry.last_diagnostic[0] == '\0') {
            text_output(out,
                "BLS duplicate detail-list update failed; automatic boot is disabled.\r\n");
        }
        text_output(out, "Diagnostic-detail status\r\n");
        text_status(out, manager->registry.bls_diagnostic_details_status);
        text_set_color(out, 0x0F);
    }
    if (manager->target_information_field == UI_INFORMATION_FEEDBACK) {
        if (manager->feedback_operation != LAUNCH_OPERATION_NONE) {
            text_output(out, "Operation: ");
            text_output(out, launch_operation_name(manager->feedback_operation));
            text_output(out, "\r\n");
        }
        if (manager->feedback_status_valid)
            text_status(out, manager->feedback_status);
        if (manager->feedback_secondary_status_valid) {
            text_output(out, "Secondary operation: ");
            text_output(out, launch_operation_name(
                manager->feedback_secondary_operation));
            text_output(out, "\r\n");
            text_status(out, manager->feedback_secondary_status);
        }
        if (manager->feedback_tertiary_status_valid) {
            text_output(out, "Additional operation: ");
            text_output(out, launch_operation_name(
                manager->feedback_tertiary_operation));
            text_output(out, "\r\n");
            text_status(out, manager->feedback_tertiary_status);
        }
    }
    text_output(out, "Target launch is disabled in this view.\r\n");
    text_output(out, "UP/DOWN: page  N/P: next/previous field\r\n");
    text_set_color(out, manager->pointer_hover_action == 3 ? 0x0A : 0x07);
    pointer_text_action_begin(manager, out, 0);
    text_output(out, manager->pointer_hover_action == 3
        ? "> I/ESC: return to boot menu"
        : "I/ESC: return to boot menu");
    pointer_text_action_end(manager, out, 0);
    text_set_color(out, 0x07);
}

EFI_STATUS ui_draw_text(BootManager *manager) {
    TextOutputState output = {0, EFI_SUCCESS};
    TextOutputState *out = &output;
    EFI_STATUS clear_status;
    if (manager == 0) return EFI_INVALID_PARAMETER;
    if (manager->ui_output_status != EFI_SUCCESS)
        return manager->ui_output_status;
    if (manager->system_table == 0) {
        manager->ui_output_status = EFI_INVALID_PARAMETER;
        return manager->ui_output_status;
    }
    pointer_text_reset_layout(manager);
    output.protocol = manager->system_table->ConOut;
    if (out->protocol == 0) {
        text_record_status(out, EFI_INVALID_PARAMETER);
        goto done;
    }
    if (out->protocol->ClearScreen == 0) {
        text_record_status(out, EFI_UNSUPPORTED);
        goto done;
    }
    clear_status = out->protocol->ClearScreen(out->protocol);
    text_record_status(out, clear_status);
    if (out->status != EFI_SUCCESS) goto done;
    text_set_color(out, 0x0B);
    text_output(out, !manager->graphics_active ||
        manager->ui_mode == UI_MODE_TARGET_INFORMATION
            ? "VESPERBOOT  //  NOCTURNE BOOT MANAGER (TEXT)\r\n"
            : "VESPERBOOT  //  NOCTURNE BOOT MANAGER\r\n");
    text_set_color(out, 0x0F);
    text_output(out, "FIRMWARE SECURE BOOT: ");
    text_output(out, secure_boot_state_name(&manager->firmware_secure_boot));
    text_output(out, "\r\n");
    if (manager->ui_mode == UI_MODE_TARGET_INFORMATION) {
        text_draw_target_information(manager, out);
        goto done;
    }
    if (manager->ui_mode == UI_MODE_BOOT_MENU) {
        text_output(out, "DISCOVERED BOOT TARGETS  |  UEFI BootOrder, BLS, and removable media.\r\n\r\n");
        if (manager->registry.count == 0) {
            text_set_color(out, 0x0E);
            text_output(out, "NO SUPPORTED BOOT TARGETS ARE AVAILABLE.\r\n");
            text_output(out, "R: rescan. BLS Type 1 entries requiring device-tree operations are rejected.\r\n");
        } else {
            UINTN end = manager->view_start + BOOT_VISIBLE_TARGETS;
            if (end > manager->registry.count) end = manager->registry.count;
            for (UINTN i = manager->view_start; i < end; i++) {
                BootTarget *target = &manager->registry.entries[i];
                const char *suffix = target->identity_ambiguous
                    ? " [AMBIG]"
                    : manager->registry.default_available &&
                      i == manager->registry.default_index
                        ? " [DEFAULT]" : "";
                pointer_text_record_item(manager, out, manager->view_start);
                text_set_color(out, i == manager->selected ? 0x0B : 0x07);
                text_output(out, i == manager->selected ? "> " : "  ");
                text_decimal(out, i + 1);
                text_output(out, ". ");
                text_output_fit(out, boot_target_text(target, target->title),
                    target->title.length + 1,
                    manager->pointer_text_columns, suffix,
                    target->identity_ambiguous ? "!" : "");
                text_output(out, "\r\n");
            }
            text_set_color(out, 0x07);
            text_output(out, "Showing ");
            text_decimal(out, manager->view_start + 1);
            text_output(out, "-");
            text_decimal(out, end);
            text_output(out, " of ");
            text_decimal(out, manager->registry.count);
            text_output(out, " targets.\r\nSkipped ");
            text_decimal(out, manager->registry.skipped_count);
            text_output(out, "; duplicates ");
            text_decimal(out, manager->registry.duplicate_count);
            text_output(out, "; conflicts ");
            text_decimal(out, manager->registry.conflict_count);
            text_output(out, ".\r\nIgnored extensions ");
            text_decimal(out, manager->registry.ignored_extension_count);
            text_output(out, "; partition-info volumes ");
            text_decimal(out, manager->registry.partition_info_volume_count);
            text_output(out, "; raw-GPT attempts ");
            text_decimal(out, manager->registry.raw_gpt_volume_count);
            text_output(out, "\r\n");
        }
    } else if (manager->ui_mode == UI_MODE_SYSTEM_CONTROLS) {
        static const char *const controls[] = {
            "Restart system", "Shut down system", "Return to boot menu",
            "Secure Boot key enrollment"
        };
        text_output(out, "SYSTEM CONTROLS  |  Firmware operations, independent of boot targets.\r\n\r\n");
        for (UINTN i = 0; i < sizeof(controls) / sizeof(controls[0]); i++) {
            pointer_text_record_item(manager, out, 0);
            text_set_color(out, i == manager->system_control_selected ? 0x0B : 0x07);
            text_output(out, i == manager->system_control_selected ? "> " : "  ");
            text_output(out, controls[i]);
            text_output(out, "\r\n");
        }
        text_set_color(out, 0x0E);
        text_output(out, "Restart and shutdown each require separate confirmation.\r\n");
    } else if (manager->ui_mode == UI_MODE_ENROLLMENT_LIST) {
        text_set_color(out, 0x0E);
        text_output(out, "KEY-SET DIRECTORY DISCOVERY\r\n");
        text_output(out, "Source: manager-origin filesystem; identity verified internally.\r\n");
        text_output(out, "Observed firmware state: ");
        text_output(out, secure_boot_state_name(&manager->firmware_secure_boot));
        text_output(out, "\r\nPolicy: ");
        if (manager->registry.secure_boot_enroll_policy == SECURE_BOOT_ENROLL_POLICY_MANUAL)
            text_output(out, "manual enabled");
        else if (manager->registry.secure_boot_enroll_policy == SECURE_BOOT_ENROLL_POLICY_OFF)
            text_output(out, "off (default)");
        else if (manager->registry.secure_boot_enroll_policy == SECURE_BOOT_ENROLL_POLICY_UNSUPPORTED_IF_SAFE)
            text_output(out, "if-safe recognized but unsupported");
        else
            text_output(out, "force recognized but unsupported");
        text_output(out, "\r\nContents are uninspected; select a directory and press ENTER to inspect.\r\n");
        text_output(out, "Discovered directories:\r\n");
        if (manager->enrollment.key_set_count == 0) text_output(out, "  (none)\r\n");
        else {
            if (manager->enrollment.selected_key_set >=
                manager->enrollment.key_set_count)
                (void)secure_boot_enrollment_select_key_set(
                    &manager->enrollment,
                    manager->enrollment.key_set_count - 1);
            UINTN shown = manager->enrollment.key_set_count < 4
                ? manager->enrollment.key_set_count : 4;
            UINTN first = manager->enrollment.selected_key_set >= shown
                ? manager->enrollment.selected_key_set - shown + 1 : 0;
            UINTN end = first + shown;
            for (UINTN i = first; i < end; i++) {
                UINTN name_length = 0;
                const CHAR16 *name = secure_boot_enrollment_key_set_name(
                    &manager->enrollment, i, &name_length);
                char name_preview[32];
                format_ucs2_name_page(name_preview, sizeof(name_preview), name,
                                      name_length, 0, 4);
                pointer_text_record_item(manager, out, first);
                text_output(out, i == manager->enrollment.selected_key_set ? "> " : "  ");
                text_output(out, name_preview);
                text_output(out, "\r\n");
            }
            text_output(out, "Showing ");
            text_decimal(out, first + 1);
            text_output(out, "-");
            text_decimal(out, end);
            text_output(out, " of ");
            text_decimal(out, manager->enrollment.key_set_count);
            text_output(out, " key sets.\r\n");
            UINTN name_length = 0;
            const CHAR16 *name = secure_boot_enrollment_key_set_name(
                &manager->enrollment, manager->enrollment.selected_key_set,
                &name_length);
            char name_page[48];
            format_ucs2_name_page(name_page, sizeof(name_page), name,
                name_length, manager->enrollment.selected_name_page_offset,
                SECURE_BOOT_ENROLL_NAME_PAGE_UNITS);
            text_output(out, "Name (UCS-2 hex): ");
            text_output(out, name_page);
            text_output(out, "\r\n");
            if (manager->enrollment.selected_name_page_offset != 0) {
                text_set_color(out, manager->pointer_hover_action == 9 ? 0x0A : 0x07);
                pointer_text_action_begin(manager, out, 1);
                text_output(out, "[ previous name page ]");
                pointer_text_action_end(manager, out, 1);
                text_output(out, "  ");
            }
            if (name != 0 &&
                manager->enrollment.selected_name_page_offset <= name_length &&
                name_length - manager->enrollment.selected_name_page_offset >
                    SECURE_BOOT_ENROLL_NAME_PAGE_UNITS) {
                text_set_color(out, manager->pointer_hover_action == 10 ? 0x0A : 0x07);
                pointer_text_action_begin(manager, out, 2);
                text_output(out, "[ next name page ]");
                pointer_text_action_end(manager, out, 2);
            }
            text_set_color(out, 0x07);
            text_output(out, "\r\nName review: ");
            text_output(out, manager->enrollment.selected_name_review_complete
                ? "complete" : "review every page before ENTER");
            text_output(out, "\r\n");
        }
        text_output(out, "Discovery performs no persistent writes. Only db.auth, KEK.auth, and PK.auth are supported; dbx.auth is a separate operation.\r\n");
    } else if (manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM) {
        text_set_color(out, 0x0C);
        text_output(out, "CONFIRM PERSISTENT FIRMWARE TRUST CHANGE\r\n");
        text_set_color(out, 0x0F);
        UINTN name_length = 0;
        const CHAR16 *name = secure_boot_enrollment_key_set_name(
            &manager->enrollment, manager->enrollment.selected_key_set,
            &name_length);
        char name_page[48];
        format_ucs2_name_page(name_page, sizeof(name_page), name, name_length,
            manager->enrollment.selected_name_page_offset,
            SECURE_BOOT_ENROLL_NAME_PAGE_UNITS);
        text_output(out, "Key set name code units (hex): ");
        text_output(out, name_page);
        text_output(out, "\r\n");
        if (manager->enrollment.selected_name_page_offset != 0) {
            text_set_color(out, manager->pointer_hover_action == 9 ? 0x0A : 0x07);
            pointer_text_action_begin(manager, out, 2);
            text_output(out, "[ previous name page ]");
            pointer_text_action_end(manager, out, 2);
            text_output(out, "  ");
        }
        if (name != 0 &&
            manager->enrollment.selected_name_page_offset <= name_length &&
            name_length - manager->enrollment.selected_name_page_offset >
                SECURE_BOOT_ENROLL_NAME_PAGE_UNITS) {
            text_set_color(out, manager->pointer_hover_action == 10 ? 0x0A : 0x07);
            pointer_text_action_begin(manager, out, 3);
            text_output(out, "[ next name page ]");
            pointer_text_action_end(manager, out, 3);
        }
        text_set_color(out, 0x07);
        text_output(out, "\r\nSource: manager-origin filesystem; identity verified internally.");
        text_output(out, "\r\nFirmware state: "); text_output(out, secure_boot_state_name(&manager->firmware_secure_boot));
        text_output(out, "\r\nEligibility: ");
        UINTN eligibility_length = text_bounded_length(
            manager->enrollment.eligibility_text,
            sizeof(manager->enrollment.eligibility_text));
        if (manager->enrollment.eligible) {
            text_output(out, "eligible at review; ");
            text_output_slice(out, manager->enrollment.eligibility_text,
                sizeof(manager->enrollment.eligibility_text), 0, 46);
            text_output(out, "\r\n");
            text_output_slice(out, manager->enrollment.eligibility_text,
                sizeof(manager->enrollment.eligibility_text), 46, 64);
            if (eligibility_length > 110) {
                text_output(out, "\r\n");
                text_output_slice(out, manager->enrollment.eligibility_text,
                    sizeof(manager->enrollment.eligibility_text), 110, 18);
            }
        } else {
            text_output(out, "ineligible; ");
            text_output_slice(out, manager->enrollment.eligibility_text,
                sizeof(manager->enrollment.eligibility_text), 0,
                sizeof(manager->enrollment.eligibility_text) - 1);
        }
        text_output(out, "\r\nAffected: db, KEK, and PK replace their current authorized contents.\r\n");
        text_output(out, "dbx remains untouched; readback must verify its prior contents.\r\n");
        text_output(out, "\r\nPersistent authenticated changes are non-transactional; PK closes Setup Mode.\r\n");
        text_output(out, manager->registry.secure_boot_enroll_action == SECURE_BOOT_ENROLL_ACTION_SHUTDOWN
            ? "Afterward: firmware shutdown request.\r\n" : "Afterward: firmware cold reboot request.\r\n");
        text_output(out, "Warning timeout: ");
        if (manager->registry.secure_boot_enroll_timeout_hidden) {
            text_output(out, "hidden; it never authorizes the operation.\r\n");
        } else {
            text_decimal(out, manager->registry.secure_boot_enroll_timeout_sec);
            text_output(out, " seconds; it never authorizes the operation.\r\n");
        }
        text_output(out, "Partial changes may need recovery; physical-presence behavior is unverified.\r\n");
        static const char *const input_names[3] = {"db.auth", "KEK.auth", "PK.auth"};
        text_output(out, "Input SHA-256 digests:\r\n");
        for (UINTN i = 0; i < 3; i++) {
            text_output(out, input_names[i]);
            text_output(out, ": ");
            text_output(out, manager->enrollment.inputs[i].sha256);
            text_output(out, "\r\n");
        }
    } else if (manager->ui_mode == UI_MODE_ENROLLMENT_RESULT) {
        text_set_color(out, manager->trust_state_changed ? 0x0C : 0x0A);
        text_output(out, "ENROLLMENT RESULT: ");
        switch (manager->enrollment.result.outcome) {
        case SECURE_BOOT_ENROLL_OUTCOME_NO_CHANGE: text_output(out, "no persistent changes observed"); break;
        case SECURE_BOOT_ENROLL_OUTCOME_COMPLETE:
            if (manager->enrollment.result.reset_returned)
                text_output(out, "trust changes verified; reset returned unexpectedly; boot blocked");
            else
                text_output(out, "trust variables verified; reset requested");
            break;
        case SECURE_BOOT_ENROLL_OUTCOME_PARTIAL: text_output(out, "partial completion; owner recovery required"); break;
        case SECURE_BOOT_ENROLL_OUTCOME_UNCERTAIN: text_output(out, "result uncertain; boot blocked"); break;
        default: text_output(out, "operation did not complete"); break;
        }
        text_output(out, "\r\n");
        static const char *const names[3] = {"db", "KEK", "PK"};
        for (UINTN i = 0; i < 3; i++) {
            text_output(out, names[i]); text_output(out, " SetVariable: ");
            if (manager->enrollment.result.set_attempted[i])
                text_status(out, manager->enrollment.result.set_status[i]);
            else
                text_output(out, "not attempted");
            text_output(out, "  readback: ");
            if (manager->enrollment.result.readback_attempted[i])
                text_status(out, manager->enrollment.result.readback_status[i]);
            else
                text_output(out, "not attempted");
            text_output(out, "  observed: ");
            text_output(out, enrollment_readback_state(&manager->enrollment.result, i));
            text_output(out, "\r\n");
        }
        text_output(out, "dbx: ");
        text_output(out, enrollment_dbx_state(&manager->enrollment.result));
        if (manager->enrollment.result.dbx_readback_attempted) {
            text_output(out, " (status ");
            text_status(out, manager->enrollment.result.dbx_readback_status);
            text_output(out, ")");
        }
        text_output(out, ".\r\n");
        if (manager->trust_state_changed)
            text_output(out, "Trust state changed or may have changed. Ordinary boot and firmware return are blocked; use separately confirmed restart/shutdown.\r\n");
        else text_output(out, "No automatic retry will occur.\r\n");
    } else {
        text_set_color(out, 0x0E);
        if (manager->ui_mode == UI_MODE_CONFIRM_RESTART)
            text_output(out, "CONFIRM FIRMWARE RESTART?\r\n\r\n");
        else
            text_output(out, "CONFIRM FIRMWARE SHUTDOWN?\r\n\r\n");
        text_set_color(out, 0x0F);
        text_output(out, "No boot target will be started.\r\n");
    }
    if (manager->ui_mode != UI_MODE_ENROLLMENT_CONFIRM)
        text_output(out, "\r\n");
    if (manager->feedback[0] != '\0') {
        text_set_color(out, manager->feedback_error ? 0x0C : 0x0A);
        if (manager->ui_mode == UI_MODE_BOOT_MENU ||
            manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM) {
            text_output(out, manager->feedback_error ? "Error: " : "Status: ");
            text_output_fit(out, manager->feedback, sizeof(manager->feedback),
                manager->pointer_text_columns,
                manager->ui_mode == UI_MODE_BOOT_MENU ? " [I details]" : "", "+");
            text_output(out, "\r\n");
            if (manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM) {
                if (manager->feedback_operation != LAUNCH_OPERATION_NONE) {
                    text_output(out, "Operation: ");
                    text_output(out, launch_operation_name(manager->feedback_operation));
                    text_output(out, "\r\n");
                }
                if (manager->feedback_status_valid)
                    text_status(out, manager->feedback_status);
                if (manager->feedback_secondary_status_valid) {
                    text_output(out, "Secondary operation: ");
                    text_output(out, launch_operation_name(
                        manager->feedback_secondary_operation));
                    text_output(out, "\r\n");
                    text_status(out, manager->feedback_secondary_status);
                }
                if (manager->feedback_tertiary_status_valid) {
                    text_output(out, "Additional operation: ");
                    text_output(out, launch_operation_name(
                        manager->feedback_tertiary_operation));
                    text_output(out, "\r\n");
                    text_status(out, manager->feedback_tertiary_status);
                }
            }
        } else {
            text_output(out, manager->feedback);
            text_output(out, "\r\n\r\n");
            if (manager->feedback_operation != LAUNCH_OPERATION_NONE) {
                text_set_color(out, 0x07);
                text_output(out, "Failing operation: ");
                text_output(out, launch_operation_name(manager->feedback_operation));
                text_output(out, "\r\n");
            }
            if (manager->feedback_status_valid) text_status(out, manager->feedback_status);
            if (manager->feedback_secondary_status_valid) {
                text_set_color(out, 0x0C);
                text_output(out, "Secondary status operation: ");
                text_output(out, launch_operation_name(manager->feedback_secondary_operation));
                text_output(out, "\r\n");
                text_status(out, manager->feedback_secondary_status);
            }
            if (manager->feedback_tertiary_status_valid) {
                text_set_color(out, 0x0C);
                text_output(out, "Additional status operation: ");
                text_output(out, launch_operation_name(manager->feedback_tertiary_operation));
                text_output(out, "\r\n");
                text_status(out, manager->feedback_tertiary_status);
            }
        }
    }
    if (manager->ui_mode == UI_MODE_BOOT_MENU &&
        manager->registry.last_diagnostic[0] != '\0' &&
        (manager->feedback[0] == '\0' || !manager->feedback_error)) {
        text_set_color(out, 0x0E);
        text_output(out, "Discovery note: ");
        if (manager->ui_mode == UI_MODE_BOOT_MENU)
            text_output_fit(out, manager->registry.last_diagnostic,
                sizeof(manager->registry.last_diagnostic),
                manager->pointer_text_columns, " [I details]", "+");
        else
            text_output(out, manager->registry.last_diagnostic);
        text_output(out, "\r\n");
    }
    if (manager->ui_mode == UI_MODE_BOOT_MENU) {
        text_set_color(out, 0x0E);
        if (manager->countdown_active) {
            text_output(out, "Automatic boot in ");
            text_decimal(out, (manager->remaining_ms + 999) / 1000);
            text_output(out, " seconds.\r\n");
        } else if (manager->countdown_cancelled) {
            text_output(out, "Automatic boot cancelled.\r\n");
        } else {
            text_output(out, "Automatic boot is disabled.\r\n");
        }
    }
    text_set_color(out, 0x07);
    if (manager->ui_mode == UI_MODE_BOOT_MENU) {
        text_output(out, "UP/DOWN move  ENTER boot  ");
        text_set_color(out, manager->pointer_hover_action == 6 ? 0x0A : 0x07);
        pointer_text_action_begin(manager, out, 0);
        text_output(out, "R: rescan");
        pointer_text_action_end(manager, out, 0);
        text_set_color(out, 0x07);
        text_output(out, "  ");
        text_set_color(out, manager->pointer_hover_action == 7 ? 0x0A : 0x07);
        pointer_text_action_begin(manager, out, 1);
        text_output(out, "I: details");
        pointer_text_action_end(manager, out, 1);
        text_set_color(out, 0x07);
        text_output(out, "  ");
        text_set_color(out, manager->pointer_hover_action == 5 ? 0x0A : 0x07);
        pointer_text_action_begin(manager, out, 2);
        text_output(out, "S: controls");
        pointer_text_action_end(manager, out, 2);
        text_set_color(out, 0x07);
        text_output(out, "  ");
        text_set_color(out, manager->pointer_hover_action == 8 ? 0x0A : 0x07);
        pointer_text_action_begin(manager, out, 3);
        text_output(out, "ESC: firmware");
        pointer_text_action_end(manager, out, 3);
        text_set_color(out, 0x07);
    } else if (manager->ui_mode == UI_MODE_SYSTEM_CONTROLS) {
        text_set_color(out, manager->pointer_hover_action == 8 ? 0x0A : 0x07);
        pointer_text_action_begin(manager, out, 0);
        text_output(out, manager->pointer_hover_action == 8
            ? "> ESC: back to boot menu"
            : "UP/DOWN: move  ENTER: select  ESC: back to boot menu");
        pointer_text_action_end(manager, out, 0);
        text_set_color(out, 0x07);
    } else if (manager->ui_mode == UI_MODE_ENROLLMENT_LIST) {
        text_set_color(out, manager->pointer_hover_action == 2 ? 0x0A : 0x07);
        pointer_text_action_begin(manager, out, 0);
        text_output(out, manager->pointer_hover_action == 2
            ? "> ESC or N: cancel"
            : "UP/DOWN select  LEFT/RIGHT review name  ENTER inspect  ESC cancel");
        pointer_text_action_end(manager, out, 0);
        text_set_color(out, 0x07);
    }
    else if (manager->ui_mode == UI_MODE_ENROLLMENT_RESULT) {
        text_set_color(out, manager->pointer_hover_action == 4 ? 0x0A : 0x07);
        pointer_text_action_begin(manager, out, 0);
        text_output(out, manager->pointer_hover_action == 4
            ? "> ENTER or ESC: return to firmware controls"
            : "ENTER or ESC: return to firmware controls");
        pointer_text_action_end(manager, out, 0);
        text_set_color(out, 0x07);
    }
    else if (manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM) {
        text_output(out, "LEFT/RIGHT or the name-page links review each code-unit page.\r\n");
        text_set_color(out, manager->pointer_hover_action == 1 ? 0x0A : 0x0F);
        pointer_text_action_begin(manager, out, 0);
        text_output(out, manager->pointer_hover_action == 1
            ? "> Y: AUTHORIZE" : "Y: AUTHORIZE");
        pointer_text_action_end(manager, out, 0);
        text_output(out, "   ");
        text_set_color(out, manager->pointer_hover_action == 2 ? 0x0A : 0x0F);
        pointer_text_action_begin(manager, out, 1);
        text_output(out, manager->pointer_hover_action == 2
            ? "> N: CANCEL" : "N: CANCEL");
        pointer_text_action_end(manager, out, 1);
    } else {
        text_set_color(out, manager->pointer_hover_action == 1 ? 0x0A : 0x0F);
        pointer_text_action_begin(manager, out, 0);
        text_output(out, manager->pointer_hover_action == 1
            ? "> Y: CONFIRM" : "Y: CONFIRM");
        pointer_text_action_end(manager, out, 0);
        text_output(out, "   ");
        text_set_color(out, manager->pointer_hover_action == 2 ? 0x0A : 0x0F);
        pointer_text_action_begin(manager, out, 1);
        text_output(out, manager->pointer_hover_action == 2
            ? "> N: CANCEL" : "N: CANCEL");
        pointer_text_action_end(manager, out, 1);
    }
done:
    if (manager->ui_output_status == EFI_SUCCESS)
        manager->ui_output_status = out->status;
    pointer_cursor_paint(manager);
    return manager->ui_output_status;
}
