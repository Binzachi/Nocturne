#include "boot_manager.h"

static int compare_text(const char *left, UINTN left_capacity,
                        const char *right, UINTN right_capacity) {
    UINTN common = left_capacity < right_capacity ? left_capacity : right_capacity;
    for (UINTN i = 0; i < common; i++) {
        UINT8 left_byte = (UINT8)left[i];
        UINT8 right_byte = (UINT8)right[i];
        if (left_byte < right_byte) return -1;
        if (left_byte > right_byte) return 1;
        if (left_byte == '\0') return 0;
    }
    if (left_capacity < right_capacity)
        return right[common] == '\0' ? 0 : -1;
    if (left_capacity > right_capacity)
        return left[common] == '\0' ? 0 : 1;
    return 0;
}

static int compare_text_sized(const char *left, UINTN left_size,
                              const char *right, UINTN right_size) {
    UINTN common = left_size < right_size ? left_size : right_size;
    for (UINTN i = 0; i < common; i++) {
        UINT8 left_byte = (UINT8)left[i];
        UINT8 right_byte = (UINT8)right[i];
        if (left_byte < right_byte) return -1;
        if (left_byte > right_byte) return 1;
    }
    if (left_size < right_size) return -1;
    if (left_size > right_size) return 1;
    return 0;
}

static UINTN text_length(const char *text, UINTN capacity) {
    UINTN length = 0;
    while (length < capacity && text[length] != '\0') length++;
    return length;
}

static int compare_bytes(const UINT8 *left, UINTN left_size,
                         const UINT8 *right, UINTN right_size) {
    BOOLEAN left_valid = left_size == 0 || left != 0;
    BOOLEAN right_valid = right_size == 0 || right != 0;
    if (left_valid != right_valid) return left_valid ? -1 : 1;
    if (!left_valid) {
        if (left_size < right_size) return -1;
        if (left_size > right_size) return 1;
        return 0;
    }
    UINTN common = left_size < right_size ? left_size : right_size;
    for (UINTN i = 0; i < common; i++) {
        if (left[i] < right[i]) return -1;
        if (left[i] > right[i]) return 1;
    }
    if (left_size < right_size) return -1;
    if (left_size > right_size) return 1;
    return 0;
}

static char version_byte(const char *text, UINTN size, UINTN index) {
    return index < size ? text[index] : '\0';
}

static BOOLEAN version_digit(char c) {
    return c >= '0' && c <= '9';
}

static BOOLEAN version_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static BOOLEAN version_character(char c) {
    return version_digit(c) || version_alpha(c) || c == '~' || c == '-' ||
           c == '^' || c == '.';
}

static int compare_version(const char *left, UINTN left_size,
                           const char *right, UINTN right_size) {
    UINTN a = 0, b = 0;
    for (;;) {
        while (a < left_size && !version_character(left[a])) a++;
        while (b < right_size && !version_character(right[b])) b++;

        char left_byte = version_byte(left, left_size, a);
        char right_byte = version_byte(right, right_size, b);

        if (left_byte == '~' || right_byte == '~') {
            if ((left_byte == '~') != (right_byte == '~')) return left_byte == '~' ? -1 : 1;
            a++;
            b++;
            continue;
        }
        if (left_byte == '\0' || right_byte == '\0') {
            if (left_byte == right_byte) return 0;
            return left_byte == '\0' ? -1 : 1;
        }
        if (left_byte == '-' || right_byte == '-') {
            if ((left_byte == '-') != (right_byte == '-')) return left_byte == '-' ? -1 : 1;
            a++;
            b++;
            continue;
        }
        if (left_byte == '^' || right_byte == '^') {
            if ((left_byte == '^') != (right_byte == '^')) return left_byte == '^' ? -1 : 1;
            a++;
            b++;
            continue;
        }
        if (left_byte == '.' || right_byte == '.') {
            if ((left_byte == '.') != (right_byte == '.')) return left_byte == '.' ? -1 : 1;
            a++;
            b++;
            continue;
        }

        if (version_digit(left_byte) || version_digit(right_byte)) {
            UINTN a_end = a, b_end = b, a_significant, b_significant;
            while (a_end < left_size && version_digit(left[a_end])) a_end++;
            while (b_end < right_size && version_digit(right[b_end])) b_end++;
            a_significant = a;
            b_significant = b;
            while (a_significant < a_end && left[a_significant] == '0') a_significant++;
            while (b_significant < b_end && right[b_significant] == '0') b_significant++;
            UINTN a_digits = a_end - a_significant, b_digits = b_end - b_significant;
            if (a_digits < b_digits) return -1;
            if (a_digits > b_digits) return 1;
            for (UINTN i = 0; i < a_digits; i++) {
                if (left[a_significant + i] < right[b_significant + i]) return -1;
                if (left[a_significant + i] > right[b_significant + i]) return 1;
            }
            a = a_end;
            b = b_end;
            continue;
        }

        UINTN a_end = a, b_end = b;
        while (a_end < left_size && version_alpha(left[a_end])) a_end++;
        while (b_end < right_size && version_alpha(right[b_end])) b_end++;
        UINTN common = (a_end - a) < (b_end - b) ? a_end - a : b_end - b;
        for (UINTN i = 0; i < common; i++) {
            if ((UINT8)left[a + i] < (UINT8)right[b + i]) return -1;
            if ((UINT8)left[a + i] > (UINT8)right[b + i]) return 1;
        }
        if (a_end - a < b_end - b) return -1;
        if (a_end - a > b_end - b) return 1;
        a = a_end;
        b = b_end;
    }
}

static void bls_filename_stem(const BootTarget *target,
                              const char **filename, UINTN *length) {
    const char *value = 0;
    UINTN size, basename_offset = 0;
    UINTN suffix_size = target->source == TARGET_SOURCE_BLS_TYPE1 ? 5 : 4;
    if (target->has_boot_count) {
        value = boot_target_text(target, target->boot_count_path);
        size = target->boot_count_path.length;
        if (value == 0) { *filename = ""; *length = 0; return; }
        for (UINTN i = 0; i < size; i++)
            if (value[i] == '/' || value[i] == '\\') basename_offset = i + 1;
        value += basename_offset;
        size -= basename_offset;
    } else if (target->source == TARGET_SOURCE_BLS_TYPE2) {
        value = boot_target_text(target, target->path);
        size = target->path.length;
        if (value == 0) { *filename = ""; *length = 0; return; }
        for (UINTN i = 0; i < size; i++)
            if (value[i] == '/' || value[i] == '\\') basename_offset = i + 1;
        value += basename_offset;
        size -= basename_offset;
    } else {
        value = boot_target_text(target, target->bls_filename);
        size = target->bls_filename.length;
    }
    if (value == 0) {
        *filename = "";
        *length = 0;
        return;
    }
    if (size >= suffix_size) size -= suffix_size;
    if (target->has_boot_count) {
        UINTN counter_offset = target->boot_count_left_offset;
        if (counter_offset <= basename_offset) {
            size = 0;
        } else {
            counter_offset -= basename_offset + 1;
            if (counter_offset < size) size = counter_offset;
        }
    }
    *filename = value;
    *length = size;
}

UINTN boot_volume_role_rank(BootVolumeRole role) {
    switch (role) {
    case BOOT_VOLUME_ESP: return 0;
    case BOOT_VOLUME_XBOOTLDR: return 1;
    case BOOT_VOLUME_OTHER: return 2;
    case BOOT_VOLUME_UNCLASSIFIED: return 3;
    }
    return 4;
}

static BOOLEAN boot_count_left_digits(const BootTarget *target,
                                      const char **left_digits,
                                      UINTN *left_width) {
    const char *path;
    UINTN path_length, left_offset, left_end;
    if (target == 0 || !target->has_boot_count || left_digits == 0 ||
        left_width == 0)
        return 0;
    path = boot_target_text(target, target->boot_count_path);
    path_length = target->boot_count_path.length;
    if (path == 0 || path_length == 0 ||
        target->boot_count_left_width == 0)
        return 0;
    left_offset = target->boot_count_left_offset;
    if (left_offset == 0 || left_offset >= path_length ||
        target->boot_count_left_width > path_length - left_offset)
        return 0;
    left_end = left_offset + target->boot_count_left_width;
    if (path[left_offset - 1] != '+') return 0;
    for (UINTN i = left_offset; i < left_end; i++)
        if (path[i] < '0' || path[i] > '9')
            return 0;
    if (target->boot_count_done_width == 0) {
        if (target->boot_count_done_offset != 0 || left_end >= path_length ||
            path[left_end] != '.')
            return 0;
    } else {
        UINTN done_offset = target->boot_count_done_offset;
        if (done_offset != left_end + 1 || done_offset >= path_length ||
            target->boot_count_done_width > path_length - done_offset ||
               path[left_end] != '-')
            return 0;
        UINTN done_end = done_offset + target->boot_count_done_width;
        if (done_end >= path_length || path[done_end] != '.')
            return 0;
        for (UINTN i = done_offset; i < done_end; i++)
            if (path[i] < '0' || path[i] > '9')
                return 0;
    }
    *left_digits = path + left_offset;
    *left_width = target->boot_count_left_width;
    return 1;
}

static BOOLEAN boot_count_done_digits(const BootTarget *target,
                                      const char **done_digits,
                                      UINTN *done_width) {
    const char *left_digits;
    UINTN left_width;
    if (target == 0 || done_digits == 0 || done_width == 0 ||
        !boot_count_left_digits(target, &left_digits, &left_width))
        return 0;
    (void)left_digits;
    (void)left_width;
    *done_digits = target->boot_count_done_width == 0
        ? "" : boot_target_text(target, target->boot_count_path) +
               target->boot_count_done_offset;
    *done_width = target->boot_count_done_width;
    return 1;
}

static int compare_decimal_counters(const char *left, UINTN left_width,
                                    const char *right, UINTN right_width) {
    UINTN left_first = 0, right_first = 0;
    while (left_first < left_width && left[left_first] == '0') left_first++;
    while (right_first < right_width && right[right_first] == '0') right_first++;
    UINTN left_digits = left_width - left_first;
    UINTN right_digits = right_width - right_first;
    if (left_digits < right_digits) return -1;
    if (left_digits > right_digits) return 1;
    for (UINTN i = 0; i < left_digits; i++) {
        if (left[left_first + i] < right[right_first + i]) return -1;
        if (left[left_first + i] > right[right_first + i]) return 1;
    }
    return 0;
}

BOOLEAN boot_target_counter_exhausted(const BootTarget *target) {
    const char *left_digits;
    UINTN left_width;
    if (target == 0 || !target->has_boot_count) return 0;
    if (!boot_count_left_digits(target, &left_digits, &left_width))
        return 1;
    for (UINTN i = 0; i < left_width; i++)
        if (left_digits[i] != '0') return 0;
    return 1;
}

static UINTN source_order_group(TargetSource source) {
    if (source == TARGET_SOURCE_BOOT_ORDER) return 0;
    if (source == TARGET_SOURCE_BLS_TYPE1 || source == TARGET_SOURCE_BLS_TYPE2)
        return 1;
    if (source == TARGET_SOURCE_REMOVABLE) return 2;
    return 3;
}

static int compare_bls_targets(const BootTarget *left, const BootTarget *right) {
    int order;
    BOOLEAN left_exhausted = boot_target_counter_exhausted(left);
    BOOLEAN right_exhausted = boot_target_counter_exhausted(right);
    if (left_exhausted != right_exhausted) return left_exhausted ? 1 : -1;
    if (left->has_sort_key != right->has_sort_key)
        return left->has_sort_key ? -1 : 1;
    if (left->has_sort_key) {
        order = compare_text_sized(
            boot_target_text(left, left->sort_key), left->sort_key.length,
            boot_target_text(right, right->sort_key), right->sort_key.length);
        if (order != 0) return order;
        order = compare_text(left->machine_id, sizeof(left->machine_id),
                             right->machine_id, sizeof(right->machine_id));
        if (order != 0) return order;
        order = compare_version(boot_target_text(left, left->version),
                                left->version.length,
                                boot_target_text(right, right->version),
                                right->version.length);
        if (order != 0) return -order;
    }
    const char *left_filename, *right_filename;
    UINTN left_length, right_length;
    bls_filename_stem(left, &left_filename, &left_length);
    bls_filename_stem(right, &right_filename, &right_length);
    order = compare_version(left_filename, left_length,
                            right_filename, right_length);
    if (order != 0) return -order;
    if (left_exhausted && right_exhausted) {
        const char *left_done = "", *right_done = "";
        UINTN left_done_width = 0, right_done_width = 0;
        BOOLEAN left_done_valid = boot_count_done_digits(
            left, &left_done, &left_done_width);
        BOOLEAN right_done_valid = boot_count_done_digits(
            right, &right_done, &right_done_width);
        if (left_done_valid && right_done_valid)
            return compare_decimal_counters(left_done, left_done_width,
                                            right_done, right_done_width);
    }
    return 0;
}

int boot_target_compare(const BootTarget *left, const BootTarget *right) {
    UINTN left_group, right_group;
    if (left == 0 || right == 0) return left == right ? 0 : (left == 0 ? -1 : 1);
    left_group = source_order_group(left->source);
    right_group = source_order_group(right->source);
    if (left_group != right_group) return left_group < right_group ? -1 : 1;
    if (left_group == 1)
        return compare_bls_targets(left, right);
    if (left->source != right->source) return left->source < right->source ? -1 : 1;
    if (left->source == TARGET_SOURCE_BOOT_ORDER || left->source == TARGET_SOURCE_VESPER_CONFIG) {
        if (left->source_order < right->source_order) return -1;
        if (left->source_order > right->source_order) return 1;
    } else {
        if (left->volume_order < right->volume_order) return -1;
        if (left->volume_order > right->volume_order) return 1;
    }
    int order = compare_text_sized(left->id, left->id_length,
                                   right->id, right->id_length);
    if (order != 0) return order;
    order = compare_text(left->volume_id, sizeof(left->volume_id),
                         right->volume_id, sizeof(right->volume_id));
    if (order != 0) return order;
    order = compare_text(left->disk_id, sizeof(left->disk_id),
                         right->disk_id, sizeof(right->disk_id));
    if (order != 0) return order;
    order = compare_text_sized(boot_target_text(left, left->path),
                               left->path.length,
                               boot_target_text(right, right->path),
                               right->path.length);
    if (order != 0) return order;
    order = compare_bytes(left->device_path, left->device_path_size,
                          right->device_path, right->device_path_size);
    if (order != 0) return order;
    return compare_bytes(left->load_options, left->load_options_size,
                         right->load_options, right->load_options_size);
}
