/* Native build-time structural checks for the unsigned x64 EFI application.
 * Retains the previous production checker's scope; not a signature, loader,
 * full PE conformance or runtime verifier. No product code is linked here. */
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#if !defined(__STDC_VERSION__) || __STDC_VERSION__ != 202311L || __STDC_HOSTED__ != 1
#error "Finalized hosted C23 is required"
#endif
static_assert(CHAR_BIT == 8 && sizeof(long) >= 8 && sizeof(void *) == 8,
              "The hosted verifier requires the established 64-bit byte/offset ABI");

static uint16_t le16(const unsigned char *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool read_at(FILE *image, uint64_t size, uint64_t offset,
                    unsigned char *bytes, size_t count)
{
    return offset <= size && (uint64_t)count <= size - offset &&
           offset <= (uint64_t)LONG_MAX &&
           fseek(image, (long)offset, SEEK_SET) == 0 &&
           fread(bytes, 1, count, image) == count;
}

static bool power_of_two(uint32_t value)
{
    return value != 0 && (value & (value - 1U)) == 0;
}

/* Fixed sizes and offsets are PE/COFF format fields, not host structure
 * layouts. Decode bytewise rather than casting possibly unaligned data. */
static const char *verify(FILE *image, uint64_t size)
{
    unsigned char dos[64];
    if (!read_at(image, size, 0, dos, sizeof dos) ||
        dos[0] != 'M' || dos[1] != 'Z')
        return "invalid or truncated executable image";

    const uint64_t pe_offset = le32(dos + 60);
    unsigned char pe[24];
    if (!read_at(image, size, pe_offset, pe, sizeof pe) ||
        pe[0] != 'P' || pe[1] != 'E' || pe[2] != 0 || pe[3] != 0)
        return "invalid or truncated executable signature";

    const uint16_t count = le16(pe + 6);
    const uint16_t optional_size = le16(pe + 20);
    const uint64_t optional_offset = pe_offset + sizeof pe;
    unsigned char optional[112];
    if (le16(pe + 4) != UINT16_C(0x8664) || count == 0 ||
        optional_size < sizeof optional || optional_offset > size ||
        optional_size > size - optional_offset ||
        !read_at(image, size, optional_offset, optional, sizeof optional))
        return "unexpected architecture or truncated executable header";
    if (le16(optional) != UINT16_C(0x20b))
        return "unexpected executable optional-header format";

    const uint32_t section_alignment = le32(optional + 32);
    const uint32_t file_alignment = le32(optional + 36);
    const uint32_t image_size = le32(optional + 56);
    const uint32_t headers_size = le32(optional + 60);
    const uint32_t directory_count = le32(optional + 108);
    if (le16(optional + 68) != 10 || !power_of_two(section_alignment) ||
        !power_of_two(file_alignment) ||
        directory_count > ((uint32_t)optional_size - 112U) / 8U)
        return "invalid EFI alignment, subsystem or directory table";
    if (image_size == 0 || image_size % section_alignment != 0 || headers_size > size)
        return "invalid executable image or header size";

    unsigned char directory[8];
    if (directory_count > 1 &&
        (!read_at(image, size, optional_offset + 112U + 8U, directory, sizeof directory) ||
         le32(directory) != 0 || le32(directory + 4) != 0))
        return "unreadable import directory or unapproved runtime import";
    if (directory_count > 4 &&
        (!read_at(image, size, optional_offset + 112U + 32U, directory, sizeof directory) ||
         le32(directory) != 0 || le32(directory + 4) != 0))
        return "unreadable certificate directory or unexpected certificate table";

    const uint64_t table = optional_offset + optional_size;
    const uint64_t table_size = (uint64_t)count * 40U;
    if (table > headers_size || table_size > (uint64_t)headers_size - table ||
        table > size || table_size > size - table ||
        fseek(image, (long)table, SEEK_SET) != 0)
        return "invalid or truncated executable section table";
    for (uint16_t index = 0; index < count; ++index) {
        unsigned char section[40];
        if (fread(section, 1, sizeof section, image) != sizeof section)
            return "unreadable executable section table";
        const uint32_t virtual_size = le32(section + 8);
        const uint32_t virtual_address = le32(section + 12);
        const uint32_t raw_size = le32(section + 16);
        const uint32_t raw_offset = le32(section + 20);
        if (raw_size != 0 &&
            (raw_offset < headers_size || raw_offset % file_alignment != 0 ||
             raw_offset > size || raw_size > size - raw_offset))
            return "invalid executable section byte range";
        if (virtual_address % section_alignment != 0 ||
            virtual_address > image_size || virtual_size > image_size - virtual_address)
            return "invalid executable section virtual range";
    }
    return nullptr;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fputs("usage: verify-efi-pe <unsigned EFI application>\n", stderr);
        return EXIT_FAILURE;
    }
    FILE *image = fopen(argv[1], "rb");
    if (image == nullptr) {
        fputs("cannot open EFI application\n", stderr);
        return EXIT_FAILURE;
    }
    const long length = fseek(image, 0, SEEK_END) == 0 ? ftell(image) : -1L;
    const char *error = length < 0 ? "cannot determine EFI image size" :
        verify(image, (uint64_t)length);
    const int closed = fclose(image);
    if (error != nullptr) {
        fputs(error, stderr);
        fputc('\n', stderr);
    }
    if (closed != 0)
        fputs("EFI image close failed\n", stderr);
    return error == nullptr && closed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
