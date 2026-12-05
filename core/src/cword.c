#include "cword/cword.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *text;
    CWTextStyle style;
} CWRun;

typedef struct {
    CWRun *runs;
    size_t count;
    size_t capacity;
    CWAlignment alignment;
    float space_before;
    float space_after;
} CWParagraph;

typedef struct {
    char *resource;
    char *description;
    char *metadata;
    uint8_t *data;
    size_t data_size;
    CWImageOptions options;
} CWImage;

typedef struct {
    char *text;
    CWParagraph paragraph;
    CWColor fill;
} CWCell;

typedef struct {
    size_t rows;
    size_t columns;
    size_t header_rows;
    float *column_widths;
    CWCell *cells;
} CWTable;

typedef enum { CW_BLOCK_PARAGRAPH, CW_BLOCK_IMAGE, CW_BLOCK_TABLE, CW_BLOCK_REMOVED } CWBlockType;

typedef struct {
    CWBlockType type;
    union {
        CWParagraph paragraph;
        CWImage image;
        CWTable table;
    } value;
} CWBlock;

struct CWDocument {
    CWPageSetup page;
    CWMeasureText measure_text;
    CWBlock *blocks;
    size_t count;
    size_t capacity;
};

typedef struct {
    CWLayoutItem *items;
    size_t count;
    size_t capacity;
} CWLayoutPage;

struct CWLayout {
    CWPageSetup page;
    CWMeasureText measure_text;
    CWLayoutPage *pages;
    size_t count;
    size_t capacity;
};

typedef struct { size_t image, offset; } CWInlineAnchor;

struct CWTextEdit {
    CWDocument *document;
    CWTextTarget target;
    CWParagraph paragraph;
    char *text;
    CWInlineAnchor *inline_anchors;
    size_t inline_anchor_count;
    int committed;
};

static char *cw_strdup(const char *value) {
    size_t length;
    char *copy;
    if (!value) value = "";
    length = strlen(value);
    copy = (char *)malloc(length + 1);
    if (copy) memcpy(copy, value, length + 1);
    return copy;
}

static char *cw_strndup(const char *value, size_t length) {
    char *copy = (char *)malloc(length + 1);
    if (!copy) return NULL;
    memcpy(copy, value, length);
    copy[length] = '\0';
    return copy;
}

static CWTextStyle style_copy(CWTextStyle source) {
    CWTextStyle result = source;
    result.font_family = cw_strdup(source.font_family ? source.font_family : "sans-serif");
    return result;
}

static void style_dispose(CWTextStyle *style) {
    free((void *)style->font_family);
    style->font_family = NULL;
}

CWTextStyle cw_text_style_default(void) {
    CWTextStyle style;
    style.font_family = "sans-serif";
    style.font_size = 12.0f;
    style.bold = 0;
    style.italic = 0;
    style.underline = 0;
    style.strikethrough = 0;
    style.foreground = (CWColor){24, 24, 27, 255};
    style.background = (CWColor){255, 255, 255, 0};
    return style;
}

CWPageSetup cw_page_setup_letter(void) {
    return (CWPageSetup){612.0f, 792.0f, 54.0f, 54.0f, 54.0f, 54.0f};
}

CWPageSetup cw_page_setup_a4(void) {
    return (CWPageSetup){595.28f, 841.89f, 56.7f, 56.7f, 56.7f, 56.7f};
}

static int reserve_blocks(CWDocument *document, size_t wanted) {
    size_t capacity;
    CWBlock *blocks;
    if (wanted <= document->capacity) return 1;
    capacity = document->capacity ? document->capacity * 2 : 8;
    while (capacity < wanted) capacity *= 2;
    blocks = (CWBlock *)realloc(document->blocks, capacity * sizeof(*blocks));
    if (!blocks) return 0;
    document->blocks = blocks;
    document->capacity = capacity;
    return 1;
}

CWDocument *cw_document_create(void) {
    CWDocument *document = (CWDocument *)calloc(1, sizeof(*document));
    if (document) document->page = cw_page_setup_letter();
    return document;
}

static void paragraph_dispose(CWParagraph *paragraph) {
    size_t index;
    for (index = 0; index < paragraph->count; ++index) {
        free(paragraph->runs[index].text);
        style_dispose(&paragraph->runs[index].style);
    }
    free(paragraph->runs);
}

static void table_dispose(CWTable *table) {
    size_t index;
    for (index = 0; table->cells && index < table->rows * table->columns; ++index) {
        free(table->cells[index].text);
        paragraph_dispose(&table->cells[index].paragraph);
    }
    free(table->cells);
    free(table->column_widths);
}

void cw_document_destroy(CWDocument *document) {
    size_t index;
    if (!document) return;
    for (index = 0; index < document->count; ++index) {
        CWBlock *block = &document->blocks[index];
        if (block->type == CW_BLOCK_PARAGRAPH) paragraph_dispose(&block->value.paragraph);
        else if (block->type == CW_BLOCK_IMAGE) {
            free(block->value.image.resource);
            free(block->value.image.description);
            free(block->value.image.metadata);
            free(block->value.image.data);
        }
        else if (block->type == CW_BLOCK_TABLE) table_dispose(&block->value.table);
    }
    free(document->blocks);
    free(document);
}

void cw_document_set_page_setup(CWDocument *document, CWPageSetup setup) {
    if (!document || !isfinite(setup.width) || !isfinite(setup.height) ||
        !isfinite(setup.margin_left) || !isfinite(setup.margin_right) ||
        !isfinite(setup.margin_top) || !isfinite(setup.margin_bottom) ||
        setup.margin_left < 0 || setup.margin_right < 0 ||
        setup.margin_top < 0 || setup.margin_bottom < 0 ||
        setup.width <= setup.margin_left + setup.margin_right ||
        setup.height <= setup.margin_top + setup.margin_bottom) return;
    document->page = setup;
}

void cw_document_set_text_measurer(CWDocument *document, CWMeasureText measure_text) {
    if (document) document->measure_text = measure_text;
}

CWPageSetup cw_document_page_setup(const CWDocument *document) {
    return document ? document->page : cw_page_setup_letter();
}

size_t cw_document_block_count(const CWDocument *document) {
    return document ? document->count : 0;
}

size_t cw_document_append_paragraph(CWDocument *document, CWAlignment alignment,
                                    float space_before, float space_after) {
    CWBlock *block;
    if (!document || !reserve_blocks(document, document->count + 1)) return SIZE_MAX;
    block = &document->blocks[document->count];
    memset(block, 0, sizeof(*block));
    block->type = CW_BLOCK_PARAGRAPH;
    block->value.paragraph.alignment = alignment;
    block->value.paragraph.space_before = space_before;
    block->value.paragraph.space_after = space_after;
    return document->count++;
}

static int paragraph_reserve(CWParagraph *paragraph, size_t wanted) {
    size_t capacity;
    CWRun *runs;
    if (wanted <= paragraph->capacity) return 1;
    capacity = paragraph->capacity ? paragraph->capacity * 2 : 4;
    while (capacity < wanted) capacity *= 2;
    runs = (CWRun *)realloc(paragraph->runs, capacity * sizeof(*runs));
    if (!runs) return 0;
    paragraph->runs = runs;
    paragraph->capacity = capacity;
    return 1;
}

static CWParagraph *get_paragraph(CWDocument *document, size_t block_index) {
    if (!document || block_index >= document->count ||
        document->blocks[block_index].type != CW_BLOCK_PARAGRAPH) return NULL;
    return &document->blocks[block_index].value.paragraph;
}

static int append_run(CWParagraph *paragraph, const char *text, size_t length, CWTextStyle style) {
    CWRun *run;
    if (!paragraph_reserve(paragraph, paragraph->count + 1)) return 0;
    run = &paragraph->runs[paragraph->count];
    run->text = cw_strndup(text, length);
    run->style = style_copy(style);
    if (!run->text || !run->style.font_family) {
        free(run->text);
        style_dispose(&run->style);
        return 0;
    }
    paragraph->count++;
    return 1;
}

int cw_paragraph_append_text(CWDocument *document, size_t block_index,
                             const char *utf8, CWTextStyle style) {
    CWParagraph *paragraph = get_paragraph(document, block_index);
    return paragraph && utf8 && append_run(paragraph, utf8, strlen(utf8), style);
}

static size_t paragraph_byte_length(const CWParagraph *paragraph) {
    size_t index, length = 0;
    for (index = 0; index < paragraph->count; ++index) length += strlen(paragraph->runs[index].text);
    return length;
}

int cw_paragraph_insert_text(CWDocument *document, size_t block_index,
                             size_t utf8_offset, const char *utf8, CWTextStyle style) {
    CWParagraph *paragraph = get_paragraph(document, block_index);
    size_t index, position = 0;
    if (!paragraph || !utf8 || utf8_offset > paragraph_byte_length(paragraph)) return 0;
    if (utf8_offset == paragraph_byte_length(paragraph))
        return cw_paragraph_append_text(document, block_index, utf8, style);
    for (index = 0; index < paragraph->count; ++index) {
        size_t length = strlen(paragraph->runs[index].text);
        if (utf8_offset <= position + length) {
            size_t local = utf8_offset - position;
            char *left = cw_strndup(paragraph->runs[index].text, local);
            char *right = cw_strdup(paragraph->runs[index].text + local);
            CWTextStyle old_style = paragraph->runs[index].style;
            size_t tail_count = paragraph->count - index - 1;
            if (!left || !right || !paragraph_reserve(paragraph, paragraph->count + 2)) {
                free(left); free(right); return 0;
            }
            free(paragraph->runs[index].text);
            if (tail_count) memmove(&paragraph->runs[index + 3], &paragraph->runs[index + 1],
                                    tail_count * sizeof(CWRun));
            paragraph->runs[index].text = left;
            paragraph->runs[index].style = old_style;
            paragraph->runs[index + 1].text = cw_strdup(utf8);
            paragraph->runs[index + 1].style = style_copy(style);
            paragraph->runs[index + 2].text = right;
            paragraph->runs[index + 2].style = style_copy(old_style);
            if (!paragraph->runs[index + 1].text || !paragraph->runs[index + 1].style.font_family ||
                !paragraph->runs[index + 2].style.font_family) return 0;
            paragraph->count += 2;
            return 1;
        }
        position += length;
    }
    return 0;
}

int cw_paragraph_delete_text(CWDocument *document, size_t block_index,
                             size_t utf8_offset, size_t byte_count) {
    CWParagraph *paragraph = get_paragraph(document, block_index);
    size_t index, position = 0, end;
    if (!paragraph || utf8_offset > paragraph_byte_length(paragraph)) return 0;
    end = utf8_offset + byte_count;
    if (end < utf8_offset || end > paragraph_byte_length(paragraph)) return 0;
    for (index = 0; index < paragraph->count; ++index) {
        CWRun *run = &paragraph->runs[index];
        size_t length = strlen(run->text);
        size_t run_start = position, run_end = position + length;
        if (utf8_offset < run_end && end > run_start) {
            size_t cut_start = utf8_offset > run_start ? utf8_offset - run_start : 0;
            size_t cut_end = end < run_end ? end - run_start : length;
            memmove(run->text + cut_start, run->text + cut_end, length - cut_end + 1);
        }
        position = run_end;
    }
    return 1;
}

CWImageOptions cw_image_options_default(float width, float height) {
    return (CWImageOptions){
        .width = width, .height = height, .spacing = 10, .opacity = 1,
        .crop_width = 1, .crop_height = 1, .placement = CW_IMAGE_IN_FLOW,
        .wrap = CW_IMAGE_ABOVE_BELOW, .alignment = CW_ALIGN_CENTER,
        .anchor = SIZE_MAX, .lock_aspect = 1, .border_color = {40, 40, 45, 255},
        .contrast = 1, .saturation = 1
    };
}

static int valid_image_options(const CWDocument *document, CWImageOptions options) {
    if (!isfinite(options.width) || !isfinite(options.height) ||
        !isfinite(options.x) || !isfinite(options.y) ||
        !isfinite(options.spacing) || !isfinite(options.rotation) || !isfinite(options.opacity) ||
        !isfinite(options.border_width) || options.border_width < 0 ||
        options.width <= 0 || options.height <= 0 || options.spacing < 0 ||
        options.opacity < 0 || options.opacity > 1 || options.placement < CW_IMAGE_IN_FLOW ||
        options.placement > CW_IMAGE_INLINE || options.wrap < CW_IMAGE_ABOVE_BELOW ||
        options.wrap > CW_IMAGE_BEHIND) return 0;
    if (options.mask < CW_IMAGE_MASK_RECTANGLE || options.mask > CW_IMAGE_MASK_OVAL ||
        !(options.brightness >= -1 && options.brightness <= 1 &&
          options.contrast >= 0 && options.contrast <= 2 &&
          options.saturation >= 0 && options.saturation <= 2)) return 0;
    if (!(options.crop_x >= 0 && options.crop_y >= 0 &&
          options.crop_width > 0 && options.crop_height > 0 &&
          options.crop_x + options.crop_width <= 1.000001f &&
          options.crop_y + options.crop_height <= 1.000001f)) return 0;
    if (options.placement == CW_IMAGE_ON_PAGE) return options.page < 100000;
    if (options.anchor == SIZE_MAX) return options.placement == CW_IMAGE_IN_FLOW;
    if (options.anchor >= document->count) return 0;
    const CWBlock *anchor = &document->blocks[options.anchor];
    CWBlockType type = anchor->type;
    if (options.placement == CW_IMAGE_INLINE) {
        if (type != CW_BLOCK_PARAGRAPH) return 0;
        size_t offset = options.anchor_offset;
        const CWParagraph *paragraph = &anchor->value.paragraph;
        for (size_t index = 0; index < paragraph->count; ++index) {
            const char *text = paragraph->runs[index].text;
            size_t length = strlen(text);
            if (offset < length) return ((unsigned char)text[offset] & 0xc0u) != 0x80u;
            offset -= length;
        }
        return offset == 0;
    }
    return type == CW_BLOCK_PARAGRAPH || type == CW_BLOCK_TABLE;
}

size_t cw_document_add_image(CWDocument *document, const char *resource,
                             const char *description, CWImageOptions options) {
    if (!document || !resource || !valid_image_options(document, options) ||
        !reserve_blocks(document, document->count + 1)) return SIZE_MAX;
    char *copy = cw_strdup(resource);
    char *label = cw_strdup(description);
    char *metadata = cw_strdup("");
    if (!copy || !label || !metadata) {
        free(copy); free(label); free(metadata); return SIZE_MAX;
    }
    CWBlock *block = &document->blocks[document->count];
    block->type = CW_BLOCK_IMAGE;
    block->value.image = (CWImage){.resource = copy, .description = label,
                                   .metadata = metadata, .options = options};
    return document->count++;
}

size_t cw_document_append_image(CWDocument *document, const char *resource,
                                float width, float height, CWAlignment alignment) {
    CWImageOptions options = cw_image_options_default(width, height);
    options.alignment = alignment;
    return cw_document_add_image(document, resource, "", options);
}

static CWImage *get_image(CWDocument *document, size_t block) {
    if (!document || block >= document->count || document->blocks[block].type != CW_BLOCK_IMAGE)
        return NULL;
    return &document->blocks[block].value.image;
}

int cw_document_image_options(const CWDocument *document, size_t block, CWImageOptions *options) {
    if (!options || !document || block >= document->count ||
        document->blocks[block].type != CW_BLOCK_IMAGE) return 0;
    *options = document->blocks[block].value.image.options;
    return 1;
}

int cw_document_set_image_options(CWDocument *document, size_t block, CWImageOptions options) {
    CWImage *image = get_image(document, block);
    if (!image || !valid_image_options(document, options)) return 0;
    image->options = options;
    return 1;
}

int cw_document_replace_image(CWDocument *document, size_t block, const char *resource) {
    CWImage *image = get_image(document, block);
    if (!image || !resource) return 0;
    char *copy = cw_strdup(resource);
    if (!copy) return 0;
    free(image->resource);
    image->resource = copy;
    return 1;
}

int cw_document_set_image_description(CWDocument *document, size_t block, const char *description) {
    CWImage *image = get_image(document, block);
    if (!image) return 0;
    char *copy = cw_strdup(description);
    if (!copy) return 0;
    free(image->description);
    image->description = copy;
    return 1;
}

int cw_document_set_image_metadata(CWDocument *document, size_t block, const char *metadata) {
    CWImage *image = get_image(document, block);
    if (!image || !metadata) return 0;
    char *copy = cw_strdup(metadata);
    if (!copy) return 0;
    free(image->metadata);
    image->metadata = copy;
    return 1;
}

int cw_document_set_image_data(CWDocument *document, size_t block, const void *data, size_t size) {
    CWImage *image = get_image(document, block);
    uint8_t *copy = NULL;
    if (!image || (size && !data)) return 0;
    if (size) {
        copy = (uint8_t *)malloc(size);
        if (!copy) return 0;
        memcpy(copy, data, size);
    }
    free(image->data);
    image->data = copy;
    image->data_size = size;
    return 1;
}

int cw_document_remove_image(CWDocument *document, size_t block) {
    CWImage *image = get_image(document, block);
    if (!image) return 0;
    free(image->resource);
    free(image->description);
    free(image->metadata);
    free(image->data);
    document->blocks[block].type = CW_BLOCK_REMOVED;
    return 1;
}

size_t cw_document_append_table(CWDocument *document, size_t rows, size_t columns,
                                const float *column_widths) {
    CWBlock *block;
    CWTable *table;
    size_t index;
    if (!document || rows == 0 || columns == 0 || rows > SIZE_MAX / columns ||
        !reserve_blocks(document, document->count + 1)) return SIZE_MAX;
    block = &document->blocks[document->count];
    memset(block, 0, sizeof(*block));
    block->type = CW_BLOCK_TABLE;
    table = &block->value.table;
    table->rows = rows;
    table->columns = columns;
    table->column_widths = (float *)calloc(columns, sizeof(float));
    table->cells = (CWCell *)calloc(rows * columns, sizeof(CWCell));
    if (!table->column_widths || !table->cells) {
        table_dispose(table);
        return SIZE_MAX;
    }
    for (index = 0; index < columns; ++index)
        table->column_widths[index] = column_widths ? column_widths[index] : 1.0f;
    for (index = 0; index < rows * columns; ++index) {
        table->cells[index].text = cw_strdup("");
        table->cells[index].fill = (CWColor){255, 255, 255, 255};
        if (!table->cells[index].text) {
            table_dispose(table);
            return SIZE_MAX;
        }
    }
    return document->count++;
}

int cw_table_set_cell(CWDocument *document, size_t block_index, size_t row, size_t column,
                      const char *utf8, CWTextStyle style, CWColor fill) {
    CWTable *table;
    CWCell *cell;
    char *copy;
    CWParagraph paragraph = {0};
    if (!document || block_index >= document->count ||
        document->blocks[block_index].type != CW_BLOCK_TABLE || !utf8) return 0;
    table = &document->blocks[block_index].value.table;
    if (row >= table->rows || column >= table->columns) return 0;
    copy = cw_strdup(utf8);
    if (!copy || !append_run(&paragraph, utf8, strlen(utf8), style)) {
        free(copy);
        paragraph_dispose(&paragraph);
        return 0;
    }
    cell = &table->cells[row * table->columns + column];
    free(cell->text);
    paragraph_dispose(&cell->paragraph);
    cell->text = copy;
    cell->paragraph = paragraph;
    cell->fill = fill;
    return 1;
}

int cw_table_set_header_rows(CWDocument *document, size_t block_index, size_t header_rows) {
    CWTable *table;
    if (!document || block_index >= document->count ||
        document->blocks[block_index].type != CW_BLOCK_TABLE) return 0;
    table = &document->blocks[block_index].value.table;
    if (header_rows > table->rows) return 0;
    table->header_rows = header_rows;
    return 1;
}

/* The file format deliberately uses fixed-width little-endian values rather than
   dumping C structs, whose enum, size_t, and padding layouts differ by platform. */
typedef struct { uint8_t *data; size_t size, capacity; int ok; } CWWriter;
typedef struct { const uint8_t *data; size_t size, offset; int ok; } CWReader;

static void writer_bytes(CWWriter *writer, const void *data, size_t size) {
    size_t wanted, capacity;
    uint8_t *grown;
    if (!writer->ok || size > SIZE_MAX - writer->size) { writer->ok = 0; return; }
    wanted = writer->size + size;
    if (wanted > writer->capacity) {
        capacity = writer->capacity ? writer->capacity : 256;
        while (capacity < wanted) {
            if (capacity > SIZE_MAX / 2) { capacity = wanted; break; }
            capacity *= 2;
        }
        grown = (uint8_t *)realloc(writer->data, capacity);
        if (!grown) { writer->ok = 0; return; }
        writer->data = grown;
        writer->capacity = capacity;
    }
    if (size) memcpy(writer->data + writer->size, data, size);
    writer->size = wanted;
}

static void writer_u8(CWWriter *writer, uint8_t value) { writer_bytes(writer, &value, 1); }
static void writer_u32(CWWriter *writer, uint32_t value) {
    uint8_t bytes[4] = {(uint8_t)value, (uint8_t)(value >> 8),
                        (uint8_t)(value >> 16), (uint8_t)(value >> 24)};
    writer_bytes(writer, bytes, sizeof(bytes));
}
static void writer_u64(CWWriter *writer, uint64_t value) {
    uint8_t bytes[8];
    size_t index;
    for (index = 0; index < 8; ++index) bytes[index] = (uint8_t)(value >> (index * 8));
    writer_bytes(writer, bytes, sizeof(bytes));
}
static void writer_float(CWWriter *writer, float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    writer_u32(writer, bits);
}
static void writer_blob(CWWriter *writer, const void *data, size_t size) {
    writer_u64(writer, (uint64_t)size);
    writer_bytes(writer, data, size);
}
static void writer_string(CWWriter *writer, const char *value) {
    if (!value) value = "";
    writer_blob(writer, value, strlen(value));
}

static void reader_bytes(CWReader *reader, void *destination, size_t size) {
    if (!reader->ok || size > reader->size - reader->offset) { reader->ok = 0; return; }
    if (size) memcpy(destination, reader->data + reader->offset, size);
    reader->offset += size;
}
static uint8_t reader_u8(CWReader *reader) {
    uint8_t value = 0; reader_bytes(reader, &value, 1); return value;
}
static uint32_t reader_u32(CWReader *reader) {
    uint8_t bytes[4] = {0};
    reader_bytes(reader, bytes, sizeof(bytes));
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
           (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}
static uint64_t reader_u64(CWReader *reader) {
    uint8_t bytes[8] = {0};
    uint64_t value = 0;
    size_t index;
    reader_bytes(reader, bytes, sizeof(bytes));
    for (index = 0; index < 8; ++index) value |= (uint64_t)bytes[index] << (index * 8);
    return value;
}
static float reader_float(CWReader *reader) {
    uint32_t bits = reader_u32(reader);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}
static int reader_size(CWReader *reader, size_t *value, size_t limit) {
    uint64_t stored = reader_u64(reader);
    if (!reader->ok || stored > (uint64_t)SIZE_MAX || stored > limit) {
        reader->ok = 0; return 0;
    }
    *value = (size_t)stored;
    return 1;
}
static char *reader_string(CWReader *reader) {
    size_t length;
    char *value;
    if (!reader_size(reader, &length, reader->size) || length > reader->size - reader->offset) {
        reader->ok = 0; return NULL;
    }
    value = (char *)malloc(length + 1);
    if (!value) { reader->ok = 0; return NULL; }
    reader_bytes(reader, value, length);
    value[length] = '\0';
    if (memchr(value, '\0', length)) { free(value); reader->ok = 0; return NULL; }
    return value;
}

static void writer_color(CWWriter *writer, CWColor color) { writer_bytes(writer, &color, 4); }
static CWColor reader_color(CWReader *reader) {
    CWColor color = {0}; reader_bytes(reader, &color, 4); return color;
}
static void writer_style(CWWriter *writer, const CWTextStyle *style) {
    writer_string(writer, style->font_family);
    writer_float(writer, style->font_size);
    writer_u8(writer, style->bold); writer_u8(writer, style->italic);
    writer_u8(writer, style->underline); writer_u8(writer, style->strikethrough);
    writer_color(writer, style->foreground); writer_color(writer, style->background);
}
static CWTextStyle reader_style(CWReader *reader) {
    CWTextStyle style = {0};
    style.font_family = reader_string(reader);
    style.font_size = reader_float(reader);
    style.bold = reader_u8(reader); style.italic = reader_u8(reader);
    style.underline = reader_u8(reader); style.strikethrough = reader_u8(reader);
    style.foreground = reader_color(reader); style.background = reader_color(reader);
    if (!isfinite(style.font_size) || style.font_size <= 0 || style.font_size > 10000 ||
        style.bold > 1 || style.italic > 1 || style.underline > 1 || style.strikethrough > 1)
        reader->ok = 0;
    return style;
}
static void writer_paragraph(CWWriter *writer, const CWParagraph *paragraph) {
    size_t index;
    writer_u32(writer, (uint32_t)paragraph->alignment);
    writer_float(writer, paragraph->space_before); writer_float(writer, paragraph->space_after);
    writer_u64(writer, (uint64_t)paragraph->count);
    for (index = 0; index < paragraph->count; ++index) {
        writer_string(writer, paragraph->runs[index].text);
        writer_style(writer, &paragraph->runs[index].style);
    }
}
static int reader_paragraph(CWReader *reader, CWParagraph *paragraph) {
    size_t count, index;
    memset(paragraph, 0, sizeof(*paragraph));
    paragraph->alignment = (CWAlignment)reader_u32(reader);
    paragraph->space_before = reader_float(reader); paragraph->space_after = reader_float(reader);
    if (paragraph->alignment < CW_ALIGN_LEFT || paragraph->alignment > CW_ALIGN_JUSTIFIED ||
        !isfinite(paragraph->space_before) || !isfinite(paragraph->space_after) ||
        !reader_size(reader, &count, 1000000)) return 0;
    for (index = 0; index < count && reader->ok; ++index) {
        char *text = reader_string(reader);
        CWTextStyle style = reader_style(reader);
        if (!reader->ok || !paragraph_reserve(paragraph, paragraph->count + 1)) {
            free(text); style_dispose(&style); reader->ok = 0; break;
        }
        paragraph->runs[paragraph->count++] = (CWRun){text, style};
    }
    return reader->ok;
}

static void writer_image_options(CWWriter *writer, const CWImageOptions *options) {
    writer_float(writer, options->width); writer_float(writer, options->height);
    writer_float(writer, options->x); writer_float(writer, options->y);
    writer_float(writer, options->spacing); writer_float(writer, options->rotation);
    writer_float(writer, options->opacity); writer_float(writer, options->crop_x);
    writer_float(writer, options->crop_y); writer_float(writer, options->crop_width);
    writer_float(writer, options->crop_height);
    writer_u32(writer, (uint32_t)options->placement); writer_u32(writer, (uint32_t)options->wrap);
    writer_u32(writer, (uint32_t)options->alignment);
    writer_u64(writer, (uint64_t)options->page);
    writer_u64(writer, options->anchor == SIZE_MAX ? UINT64_MAX : (uint64_t)options->anchor);
    writer_u64(writer, (uint64_t)options->anchor_offset); writer_u32(writer, (uint32_t)options->layer);
    writer_u8(writer, options->lock_aspect); writer_u8(writer, options->flip_x);
    writer_u8(writer, options->flip_y); writer_float(writer, options->border_width);
    writer_color(writer, options->border_color); writer_u8(writer, options->shadow);
    writer_u32(writer, (uint32_t)options->mask); writer_float(writer, options->brightness);
    writer_float(writer, options->contrast); writer_float(writer, options->saturation);
}
static CWImageOptions reader_image_options(CWReader *reader) {
    CWImageOptions options = {0};
    uint64_t page, anchor, anchor_offset;
    options.width = reader_float(reader); options.height = reader_float(reader);
    options.x = reader_float(reader); options.y = reader_float(reader);
    options.spacing = reader_float(reader); options.rotation = reader_float(reader);
    options.opacity = reader_float(reader); options.crop_x = reader_float(reader);
    options.crop_y = reader_float(reader); options.crop_width = reader_float(reader);
    options.crop_height = reader_float(reader);
    options.placement = (CWImagePlacement)reader_u32(reader);
    options.wrap = (CWImageWrap)reader_u32(reader); options.alignment = (CWAlignment)reader_u32(reader);
    page = reader_u64(reader); anchor = reader_u64(reader); anchor_offset = reader_u64(reader);
    if (page > SIZE_MAX || (anchor != UINT64_MAX && anchor > SIZE_MAX) || anchor_offset > SIZE_MAX)
        reader->ok = 0;
    options.page = (size_t)page; options.anchor = anchor == UINT64_MAX ? SIZE_MAX : (size_t)anchor;
    options.anchor_offset = (size_t)anchor_offset; options.layer = (int32_t)reader_u32(reader);
    options.lock_aspect = reader_u8(reader); options.flip_x = reader_u8(reader);
    options.flip_y = reader_u8(reader); options.border_width = reader_float(reader);
    options.border_color = reader_color(reader); options.shadow = reader_u8(reader);
    options.mask = (CWImageMask)reader_u32(reader); options.brightness = reader_float(reader);
    options.contrast = reader_float(reader); options.saturation = reader_float(reader);
    if (options.alignment < CW_ALIGN_LEFT || options.alignment > CW_ALIGN_JUSTIFIED ||
        options.lock_aspect > 1 || options.flip_x > 1 || options.flip_y > 1 || options.shadow > 1)
        reader->ok = 0;
    return options;
}

int cw_document_serialize(const CWDocument *document, void **data, size_t *size) {
    static const uint8_t magic[8] = {'C','H','A','N','T','F','L','W'};
    CWWriter writer = {.ok = 1};
    size_t block_index;
    if (!document || !data || !size) return 0;
    *data = NULL; *size = 0;
    writer_bytes(&writer, magic, sizeof(magic)); writer_u32(&writer, 1);
    writer_float(&writer, document->page.width); writer_float(&writer, document->page.height);
    writer_float(&writer, document->page.margin_top); writer_float(&writer, document->page.margin_right);
    writer_float(&writer, document->page.margin_bottom); writer_float(&writer, document->page.margin_left);
    writer_u64(&writer, (uint64_t)document->count);
    for (block_index = 0; block_index < document->count && writer.ok; ++block_index) {
        const CWBlock *block = &document->blocks[block_index];
        writer_u8(&writer, (uint8_t)block->type);
        if (block->type == CW_BLOCK_PARAGRAPH) writer_paragraph(&writer, &block->value.paragraph);
        else if (block->type == CW_BLOCK_IMAGE) {
            const CWImage *image = &block->value.image;
            writer_string(&writer, image->resource); writer_string(&writer, image->description);
            writer_string(&writer, image->metadata); writer_image_options(&writer, &image->options);
            writer_blob(&writer, image->data, image->data_size);
        } else if (block->type == CW_BLOCK_TABLE) {
            const CWTable *table = &block->value.table;
            size_t index;
            writer_u64(&writer, table->rows); writer_u64(&writer, table->columns);
            writer_u64(&writer, table->header_rows);
            for (index = 0; index < table->columns; ++index) writer_float(&writer, table->column_widths[index]);
            for (index = 0; index < table->rows * table->columns; ++index) {
                writer_string(&writer, table->cells[index].text);
                writer_color(&writer, table->cells[index].fill);
                writer_paragraph(&writer, &table->cells[index].paragraph);
            }
        } else if (block->type != CW_BLOCK_REMOVED) writer.ok = 0;
    }
    if (!writer.ok) { free(writer.data); return 0; }
    *data = writer.data; *size = writer.size;
    return 1;
}

CWDocument *cw_document_deserialize(const void *data, size_t size) {
    static const uint8_t magic[8] = {'C','H','A','N','T','F','L','W'};
    uint8_t actual_magic[8];
    CWReader reader = {(const uint8_t *)data, size, 0, data != NULL};
    CWDocument *document = NULL;
    size_t count, block_index;
    CWPageSetup page;
    reader_bytes(&reader, actual_magic, sizeof(actual_magic));
    if (!reader.ok || memcmp(actual_magic, magic, sizeof(magic)) || reader_u32(&reader) != 1) return NULL;
    page.width = reader_float(&reader); page.height = reader_float(&reader);
    page.margin_top = reader_float(&reader); page.margin_right = reader_float(&reader);
    page.margin_bottom = reader_float(&reader); page.margin_left = reader_float(&reader);
    if (!reader_size(&reader, &count, 1000000)) return NULL;
    document = cw_document_create();
    if (!document) return NULL;
    cw_document_set_page_setup(document, page);
    if (memcmp(&document->page, &page, sizeof(page)) || !reserve_blocks(document, count)) reader.ok = 0;
    for (block_index = 0; block_index < count && reader.ok; ++block_index) {
        CWBlock *block = &document->blocks[document->count++];
        memset(block, 0, sizeof(*block));
        block->type = (CWBlockType)reader_u8(&reader);
        if (block->type == CW_BLOCK_PARAGRAPH) {
            reader_paragraph(&reader, &block->value.paragraph);
        } else if (block->type == CW_BLOCK_IMAGE) {
            CWImage *image = &block->value.image;
            size_t data_size;
            image->resource = reader_string(&reader); image->description = reader_string(&reader);
            image->metadata = reader_string(&reader); image->options = reader_image_options(&reader);
            if (reader_size(&reader, &data_size, 512u * 1024u * 1024u) &&
                data_size <= reader.size - reader.offset) {
                if (data_size) {
                    image->data = (uint8_t *)malloc(data_size);
                    if (!image->data) reader.ok = 0;
                    else reader_bytes(&reader, image->data, data_size);
                }
                image->data_size = data_size;
            } else reader.ok = 0;
        } else if (block->type == CW_BLOCK_TABLE) {
            CWTable *table = &block->value.table;
            size_t index;
            if (!reader_size(&reader, &table->rows, 100000) ||
                !reader_size(&reader, &table->columns, 10000) ||
                !reader_size(&reader, &table->header_rows, 100000) ||
                !table->rows || !table->columns || table->rows > SIZE_MAX / table->columns ||
                table->header_rows > table->rows) { reader.ok = 0; continue; }
            table->column_widths = (float *)calloc(table->columns, sizeof(float));
            table->cells = (CWCell *)calloc(table->rows * table->columns, sizeof(CWCell));
            if (!table->column_widths || !table->cells) { reader.ok = 0; continue; }
            for (index = 0; index < table->columns; ++index) {
                table->column_widths[index] = reader_float(&reader);
                if (!isfinite(table->column_widths[index]) || table->column_widths[index] <= 0) reader.ok = 0;
            }
            for (index = 0; index < table->rows * table->columns && reader.ok; ++index) {
                table->cells[index].text = reader_string(&reader);
                table->cells[index].fill = reader_color(&reader);
                reader_paragraph(&reader, &table->cells[index].paragraph);
            }
        } else if (block->type != CW_BLOCK_REMOVED) reader.ok = 0;
    }
    if (reader.ok && reader.offset != reader.size) reader.ok = 0;
    if (reader.ok) {
        for (block_index = 0; block_index < document->count; ++block_index)
            if (document->blocks[block_index].type == CW_BLOCK_IMAGE &&
                !valid_image_options(document, document->blocks[block_index].value.image.options)) {
                reader.ok = 0; break;
            }
    }
    if (!reader.ok) { cw_document_destroy(document); return NULL; }
    return document;
}

void cw_document_serialized_data_destroy(void *data) { free(data); }

static int layout_add_page(CWLayout *layout) {
    CWLayoutPage *pages;
    size_t capacity;
    if (layout->count == layout->capacity) {
        capacity = layout->capacity ? layout->capacity * 2 : 4;
        pages = (CWLayoutPage *)realloc(layout->pages, capacity * sizeof(*pages));
        if (!pages) return 0;
        layout->pages = pages;
        layout->capacity = capacity;
    }
    memset(&layout->pages[layout->count++], 0, sizeof(CWLayoutPage));
    return 1;
}

static int layout_ensure_page(CWLayout *layout, size_t page) {
    while (layout->count <= page)
        if (!layout_add_page(layout)) return 0;
    return 1;
}

static int advance_page(CWLayout *layout, size_t *page, float *y) {
    ++*page;
    *y = layout->page.margin_top;
    return layout_ensure_page(layout, *page);
}

static CWLayoutItem *layout_add_item(CWLayout *layout, size_t page_index) {
    CWLayoutPage *page = &layout->pages[page_index];
    CWLayoutItem *items;
    size_t capacity;
    if (page->count == page->capacity) {
        capacity = page->capacity ? page->capacity * 2 : 16;
        items = (CWLayoutItem *)realloc(page->items, capacity * sizeof(*items));
        if (!items) return NULL;
        page->items = items;
        page->capacity = capacity;
    }
    memset(&page->items[page->count], 0, sizeof(CWLayoutItem));
    return &page->items[page->count++];
}

static size_t utf8_codepoints(const char *text, size_t length) {
    size_t index, count = 0;
    for (index = 0; index < length; ++index)
        if (((unsigned char)text[index] & 0xc0u) != 0x80u) ++count;
    return count;
}

static float text_width(const CWLayout *layout, const char *text, size_t length,
                        const CWTextStyle *style) {
    if (layout->measure_text && length > 0) {
        float width = layout->measure_text(text, length, style);
        if (isfinite(width) && width >= 0) return width;
    }
    float weight = style->bold ? 0.57f : 0.53f;
    return (float)utf8_codepoints(text, length) * style->font_size * weight;
}

static size_t utf8_next(const char *text, size_t offset, size_t length) {
    size_t next = offset + 1;
    while (next < length && ((unsigned char)text[next] & 0xc0u) == 0x80u) ++next;
    return next;
}

static int utf8_boundary(const char *text, size_t offset) {
    return ((unsigned char)text[offset] & 0xc0u) != 0x80u;
}

static CWCell *get_edit_cell(CWDocument *document, CWTextTarget target) {
    CWBlock *block = &document->blocks[target.block_index];
    if (block->type != CW_BLOCK_TABLE) return NULL;
    CWTable *table = &block->value.table;
    if (target.row >= table->rows || target.column >= table->columns) return NULL;
    return &table->cells[target.row * table->columns + target.column];
}

CWTextEdit *cw_text_edit_begin(CWDocument *document, CWTextTarget target) {
    if (!document || target.block_index >= document->count) return NULL;
    CWParagraph *source = NULL;
    if (target.type == CW_ITEM_TABLE_CELL) {
        CWCell *cell = get_edit_cell(document, target);
        if (cell) source = &cell->paragraph;
    } else if (target.type == CW_ITEM_TEXT) {
        source = get_paragraph(document, target.block_index);
    }
    if (!source) return NULL;
    CWTextEdit *edit = (CWTextEdit *)calloc(1, sizeof(*edit));
    if (!edit) return NULL;
    edit->document = document;
    edit->target = target;
    edit->text = (char *)malloc(paragraph_byte_length(source) + 1);
    if (!edit->text) goto fail;
    edit->paragraph = (CWParagraph){
        .alignment = source->alignment,
        .space_before = source->space_before,
        .space_after = source->space_after
    };
    size_t offset = 0;
    for (size_t index = 0; index < source->count; ++index) {
        const CWRun *run = &source->runs[index];
        size_t length = strlen(run->text);
        if (!append_run(&edit->paragraph, run->text, length, run->style)) goto fail;
        memcpy(edit->text + offset, run->text, length);
        offset += length;
    }
    edit->text[offset] = '\0';
    return edit;
fail:
    cw_text_edit_destroy(edit);
    return NULL;
}

void cw_text_edit_destroy(CWTextEdit *edit) {
    if (!edit) return;
    paragraph_dispose(&edit->paragraph);
    free(edit->text);
    free(edit->inline_anchors);
    free(edit);
}

const char *cw_text_edit_text(const CWTextEdit *edit) {
    return edit && !edit->committed ? edit->text : NULL;
}

static CWTextStyle style_at(const CWParagraph *paragraph, size_t offset) {
    for (size_t index = 0; index < paragraph->count; ++index) {
        const CWRun *run = &paragraph->runs[index];
        size_t length = strlen(run->text);
        if (offset < length) return run->style;
        offset -= length;
    }
    return paragraph->count ? paragraph->runs[paragraph->count - 1].style : cw_text_style_default();
}

static int same_color(CWColor a, CWColor b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static CWStyleFields style_differences(CWTextStyle a, CWTextStyle b) {
    CWStyleFields fields = 0;
    if (strcmp(a.font_family, b.font_family) != 0) fields |= CW_STYLE_FONT;
    if (a.font_size != b.font_size) fields |= CW_STYLE_SIZE;
    if (a.bold != b.bold) fields |= CW_STYLE_BOLD;
    if (a.italic != b.italic) fields |= CW_STYLE_ITALIC;
    if (a.underline != b.underline) fields |= CW_STYLE_UNDERLINE;
    if (a.strikethrough != b.strikethrough) fields |= CW_STYLE_STRIKE;
    if (!same_color(a.foreground, b.foreground)) fields |= CW_STYLE_FOREGROUND;
    if (!same_color(a.background, b.background)) fields |= CW_STYLE_BACKGROUND;
    return fields;
}

static CWTextStyle merge_style(CWTextStyle base, CWTextStyle style, CWStyleFields fields) {
    if (fields & CW_STYLE_FONT) base.font_family = style.font_family ? style.font_family : "sans-serif";
    if (fields & CW_STYLE_SIZE) base.font_size = style.font_size;
    if (fields & CW_STYLE_BOLD) base.bold = style.bold;
    if (fields & CW_STYLE_ITALIC) base.italic = style.italic;
    if (fields & CW_STYLE_UNDERLINE) base.underline = style.underline;
    if (fields & CW_STYLE_STRIKE) base.strikethrough = style.strikethrough;
    if (fields & CW_STYLE_FOREGROUND) base.foreground = style.foreground;
    if (fields & CW_STYLE_BACKGROUND) base.background = style.background;
    return base;
}

static int append_edit_run(CWParagraph *paragraph, const char *text, size_t length,
                           CWTextStyle style) {
    if (paragraph->count == 0) return append_run(paragraph, text, length, style);
    CWRun *last = &paragraph->runs[paragraph->count - 1];
    if (style_differences(last->style, style)) return append_run(paragraph, text, length, style);
    size_t old_length = strlen(last->text);
    char *combined = (char *)realloc(last->text, old_length + length + 1);
    if (!combined) return 0;
    memcpy(combined + old_length, text, length);
    combined[old_length + length] = '\0';
    last->text = combined;
    return 1;
}

static int append_slice(CWParagraph *output, const CWParagraph *source, size_t start, size_t end,
                        const CWTextStyle *style, CWStyleFields fields) {
    size_t position = 0;
    for (size_t index = 0; index < source->count && position < end; ++index) {
        const CWRun *run = &source->runs[index];
        size_t run_end = position + strlen(run->text);
        size_t first = start > position ? start : position;
        size_t last = end < run_end ? end : run_end;
        if (first < last) {
            CWTextStyle formatted = style ? merge_style(run->style, *style, fields) : run->style;
            if (!append_edit_run(output, run->text + (first - position), last - first, formatted))
                return 0;
        }
        position = run_end;
    }
    return 1;
}

static int replace_staged_paragraph(CWParagraph *paragraph, size_t old_length, size_t start,
                                    size_t end, const char *text, size_t inserted_length) {
    /* A replacement inherits the first removed character; an insertion uses
       the preceding character when available. */
    size_t style_offset = (end == start && start > 0) ? start - 1 : start;
    CWTextStyle style = style_at(paragraph, style_offset);
    CWParagraph result = *paragraph;
    result.runs = NULL;
    result.count = result.capacity = 0;
    if (!append_slice(&result, paragraph, 0, start, NULL, 0) ||
        ((inserted_length > 0 || end - start == old_length) &&
         !append_edit_run(&result, text, inserted_length, style)) ||
        !append_slice(&result, paragraph, end, old_length, NULL, 0)) {
        paragraph_dispose(&result);
        return 0;
    }
    paragraph_dispose(paragraph);
    *paragraph = result;
    return 1;
}

static int capture_inline_anchors(CWTextEdit *edit) {
    if (edit->target.type != CW_ITEM_TEXT || edit->inline_anchors) return 1;
    const CWDocument *document = edit->document;
    size_t count = 0;
    for (size_t id = 0; id < document->count; ++id) {
        const CWBlock *block = &document->blocks[id];
        if (block->type == CW_BLOCK_IMAGE && block->value.image.options.placement == CW_IMAGE_INLINE &&
            block->value.image.options.anchor == edit->target.block_index) ++count;
    }
    if (!count) return 1;
    edit->inline_anchors = (CWInlineAnchor *)malloc(count * sizeof(*edit->inline_anchors));
    if (!edit->inline_anchors) return 0;
    for (size_t id = 0; id < document->count; ++id) {
        const CWBlock *block = &document->blocks[id];
        if (block->type != CW_BLOCK_IMAGE || block->value.image.options.placement != CW_IMAGE_INLINE ||
            block->value.image.options.anchor != edit->target.block_index) continue;
        edit->inline_anchors[edit->inline_anchor_count++] =
            (CWInlineAnchor){id, block->value.image.options.anchor_offset};
    }
    return 1;
}

static int replace_staged_text(CWTextEdit *edit, size_t start, size_t end,
                               const char *text, size_t inserted_length) {
    size_t old_length = strlen(edit->text);
    size_t retained_length = old_length - (end - start);
    if (inserted_length >= SIZE_MAX - retained_length || !capture_inline_anchors(edit)) return 0;
    char *copy = (char *)malloc(retained_length + inserted_length + 1);
    if (!copy) return 0;
    memcpy(copy, edit->text, start);
    memcpy(copy + start, text, inserted_length);
    memcpy(copy + start + inserted_length, edit->text + end, old_length - end + 1);
    if (!replace_staged_paragraph(&edit->paragraph, old_length, start, end, text, inserted_length)) {
        free(copy);
        return 0;
    }
    free(edit->text);
    edit->text = copy;
    for (size_t id = 0; id < edit->inline_anchor_count; ++id) {
        size_t *offset = &edit->inline_anchors[id].offset;
        if (*offset > start) *offset = *offset >= end ? *offset - (end - start) + inserted_length : start;
    }
    return 1;
}

static int editable_range(const CWTextEdit *edit, size_t offset, size_t length) {
    if (!edit || edit->committed) return 0;
    size_t old_length = strlen(edit->text);
    return offset <= old_length && length <= old_length - offset &&
           utf8_boundary(edit->text, offset) && utf8_boundary(edit->text, offset + length);
}

int cw_text_edit_replace(CWTextEdit *edit, size_t offset, size_t length, const char *utf8) {
    if (!utf8 || !editable_range(edit, offset, length)) return 0;
    if (!length && !*utf8) return 1;
    return replace_staged_text(edit, offset, offset + length, utf8, strlen(utf8));
}

int cw_text_edit_style(const CWTextEdit *edit, size_t offset, size_t length,
                       CWTextStyle *style, CWStyleFields *mixed) {
    if (!style || !editable_range(edit, offset, length)) return 0;
    *style = style_at(&edit->paragraph, length == 0 && offset > 0 ? offset - 1 : offset);
    if (!mixed) return 1;
    *mixed = 0;
    if (!length) return 1;
    size_t position = 0, end = offset + length;
    for (size_t index = 0; index < edit->paragraph.count && position < end; ++index) {
        const CWRun *run = &edit->paragraph.runs[index];
        size_t run_end = position + strlen(run->text);
        if (run_end > offset && run_end > position) *mixed |= style_differences(*style, run->style);
        position = run_end;
    }
    return 1;
}

int cw_text_edit_format(CWTextEdit *edit, size_t offset, size_t length,
                        CWTextStyle style, CWStyleFields fields) {
    if (!editable_range(edit, offset, length)) return 0;
    if ((fields & CW_STYLE_SIZE) && (!isfinite(style.font_size) || style.font_size <= 0)) return 0;
    size_t total = strlen(edit->text);
    if (!fields || (!length && total)) return 1;
    CWParagraph *source = &edit->paragraph;
    CWParagraph result = *source;
    result.runs = NULL;
    result.count = result.capacity = 0;
    int ok = total ? append_slice(&result, source, 0, offset, NULL, 0) &&
                     append_slice(&result, source, offset, offset + length, &style, fields) &&
                     append_slice(&result, source, offset + length, total, NULL, 0)
                   : append_run(&result, "", 0, merge_style(style_at(source, 0), style, fields));
    if (!ok) { paragraph_dispose(&result); return 0; }
    paragraph_dispose(source);
    *source = result;
    return 1;
}

CWAlignment cw_text_edit_alignment(const CWTextEdit *edit) {
    return edit && !edit->committed ? edit->paragraph.alignment : CW_ALIGN_LEFT;
}

int cw_text_edit_set_alignment(CWTextEdit *edit, CWAlignment alignment) {
    if (!edit || edit->committed ||
        (alignment != CW_ALIGN_LEFT && alignment != CW_ALIGN_CENTER && alignment != CW_ALIGN_RIGHT)) return 0;
    edit->paragraph.alignment = alignment;
    return 1;
}

int cw_text_edit_update(CWTextEdit *edit, const char *utf8) {
    if (!edit || edit->committed || !utf8) return 0;
    if (strcmp(edit->text, utf8) == 0) return 1;
    const char *old_text = edit->text;
    size_t old_end = strlen(old_text), new_end = strlen(utf8), prefix = 0;
    while (old_text[prefix] && old_text[prefix] == utf8[prefix]) ++prefix;
    while (prefix > 0 && (!utf8_boundary(old_text, prefix) || !utf8_boundary(utf8, prefix)))
        --prefix;
    while (old_end > prefix && new_end > prefix && old_text[old_end - 1] == utf8[new_end - 1]) {
        --old_end;
        --new_end;
    }
    while (!utf8_boundary(old_text, old_end) || !utf8_boundary(utf8, new_end)) {
        ++old_end;
        ++new_end;
    }
    return replace_staged_text(edit, prefix, old_end, utf8 + prefix, new_end - prefix);
}

static CWLayout *layout_with_edit(CWTextEdit *edit, int commit) {
    if (!edit || edit->committed) return NULL;
    CWCell *cell = edit->target.type == CW_ITEM_TABLE_CELL ? get_edit_cell(edit->document, edit->target) : NULL;
    CWParagraph *paragraph = cell ? &cell->paragraph : get_paragraph(edit->document, edit->target.block_index);
    CWParagraph previous = *paragraph;
    char *previous_text = cell ? cell->text : NULL;
    if (cell) cell->text = edit->text;
    *paragraph = edit->paragraph;
    for (size_t index = 0; index < edit->inline_anchor_count; ++index) {
        CWInlineAnchor *anchor = &edit->inline_anchors[index];
        CWImageOptions *options = &edit->document->blocks[anchor->image].value.image.options;
        size_t previous_offset = options->anchor_offset;
        options->anchor_offset = anchor->offset;
        anchor->offset = previous_offset;
    }
    CWLayout *layout = cw_document_layout(edit->document);
    if (layout && commit) {
        edit->paragraph = previous;
        if (cell) edit->text = previous_text;
    } else {
        *paragraph = previous;
        if (cell) cell->text = previous_text;
        for (size_t index = 0; index < edit->inline_anchor_count; ++index) {
            CWInlineAnchor *anchor = &edit->inline_anchors[index];
            CWImageOptions *options = &edit->document->blocks[anchor->image].value.image.options;
            size_t preview_offset = options->anchor_offset;
            options->anchor_offset = anchor->offset;
            anchor->offset = preview_offset;
        }
    }
    edit->committed = layout != NULL && commit;
    return layout;
}

CWLayout *cw_text_edit_preview(CWTextEdit *edit) { return layout_with_edit(edit, 0); }
CWLayout *cw_text_edit_commit(CWTextEdit *edit) { return layout_with_edit(edit, 1); }

static float alignment_offset(CWAlignment alignment, float used, float available) {
    if (alignment == CW_ALIGN_CENTER) return (available - used) * 0.5f;
    if (alignment == CW_ALIGN_RIGHT) return available - used;
    return 0.0f;
}

static void align_line(CWLayoutPage *page, size_t start, CWAlignment alignment,
                       float left, float available, float used) {
    size_t index;
    float offset = alignment_offset(alignment, used, available);
    (void)left;
    if (offset < 0.0f) offset = 0.0f;
    for (index = start; index < page->count; ++index) {
        page->items[index].x += offset;
        if (page->items[index].type == CW_ITEM_IMAGE) page->items[index].image_bounds.x += offset;
    }
}

static int add_text_item(CWLayout *layout, size_t page_index, uint32_t block_index,
                         float x, float y, float width, const char *text, size_t length, size_t offset,
                         const CWTextStyle *style) {
    CWLayoutItem *item = layout_add_item(layout, page_index);
    if (!item) return 0;
    item->type = CW_ITEM_TEXT;
    item->x = x;
    item->y = y;
    item->width = width;
    item->height = style->font_size * 1.25f;
    item->text = cw_strndup(text, length);
    item->style = style_copy(*style);
    item->block_index = block_index;
    item->text_offset = offset;
    return item->text && item->style.font_family;
}

static int add_empty_line(CWLayout *layout, size_t page_index, uint32_t block_index,
                          float x, float y, size_t offset, const CWTextStyle *style) {
    return add_text_item(layout, page_index, block_index, x, y, 12.0f, "", 0, offset, style);
}

typedef struct { float left, right; } CWTextBand;

static int wraps_text(const CWLayoutItem *item) {
    return item->type == CW_ITEM_IMAGE &&
           item->image.placement != CW_IMAGE_INLINE &&
           (item->image.placement == CW_IMAGE_IN_FLOW ||
            item->image.wrap == CW_IMAGE_AROUND || item->image.wrap == CW_IMAGE_ABOVE_BELOW);
}

static CWRect wrap_bounds(const CWLayout *layout, const CWLayoutItem *item) {
    CWRect box = item->image_bounds;
    float spacing = item->image.spacing;
    box.x -= spacing;
    box.y -= spacing;
    box.width += 2 * spacing;
    box.height += 2 * spacing;
    if (item->image.placement == CW_IMAGE_IN_FLOW || item->image.wrap == CW_IMAGE_ABOVE_BELOW) {
        box.x = 0;
        box.width = layout->page.width;
    }
    return box;
}

/* The next usable part of a line, accounting for overlapping exclusions. */
static int next_text_band(const CWLayout *layout, size_t page, float y, float height,
                          float from, CWTextBand *band, float *clear_y) {
    const CWLayoutPage *current = &layout->pages[page];
    float edge = layout->page.width - layout->page.margin_right;
    float minimum = fminf(36, edge - layout->page.margin_left);
    *clear_y = layout->page.height - layout->page.margin_bottom;
    while (from < edge) {
        float end = edge, blocked_until = from;
        for (size_t index = 0; index < current->count; ++index) {
            const CWLayoutItem *item = &current->items[index];
            if (!wraps_text(item)) continue;
            CWRect box = wrap_bounds(layout, item);
            float right = box.x + box.width, bottom = box.y + box.height;
            if (box.y >= y + height || bottom <= y || right <= from || box.x >= edge) continue;
            *clear_y = fminf(*clear_y, bottom);
            if (box.x <= from) blocked_until = fmaxf(blocked_until, right);
            else end = fminf(end, box.x);
        }
        if (blocked_until > from) from = blocked_until;
        else if (end - from >= minimum) {
            *band = (CWTextBand){from, end};
            return 1;
        } else from = end;
    }
    return 0;
}

/* Full-width blocks such as tables use the same exclusions as text lines. */
static float full_width_limit(const CWLayout *layout, size_t page, float y, float height,
                              float *next_y) {
    const CWLayoutPage *current = &layout->pages[page];
    float bottom = layout->page.height - layout->page.margin_bottom;
    float right = layout->page.width - layout->page.margin_right;
    *next_y = y;
    for (size_t index = 0; index < current->count; ++index) {
        const CWLayoutItem *item = &current->items[index];
        if (!wraps_text(item)) continue;
        CWRect box = wrap_bounds(layout, item);
        if (box.x >= right || box.x + box.width <= layout->page.margin_left ||
            box.y + box.height <= y) continue;
        if (box.y < y + height) *next_y = fmaxf(*next_y, box.y + box.height);
        bottom = fminf(bottom, box.y);
    }
    return bottom;
}

typedef struct { size_t run, offset, length, absolute; } CWParagraphCursor;
typedef struct { float width, height, outer_width, outer_height; } CWImageSize;

static CWImageSize image_size(const CWImage *image, float max_width, float max_height);
static int place_image(CWLayout *layout, const CWImage *image, uint32_t block, size_t page,
                       CWImageSize size, float x, float y);

static size_t next_inline_image(const CWDocument *document, const size_t *next, size_t id) {
    while (id != SIZE_MAX && document->blocks[id].value.image.options.placement != CW_IMAGE_INLINE)
        id = next[id];
    return id;
}

static void normalize_cursor(CWParagraphCursor *cursor, const CWParagraph *paragraph) {
    while (cursor->run < paragraph->count && cursor->offset == cursor->length) {
        ++cursor->run;
        cursor->offset = 0;
        cursor->length = cursor->run < paragraph->count ?
                         strlen(paragraph->runs[cursor->run].text) : 0;
    }
}

static void discard_text_line(CWLayoutPage *page, size_t start) {
    while (page->count > start) {
        CWLayoutItem *item = &page->items[--page->count];
        free((void *)item->text);
        free((void *)item->resource);
        free((void *)item->image_description);
        free((void *)item->image_metadata);
        free((void *)item->image_data);
        style_dispose(&item->style);
    }
}

static int layout_paragraph(CWLayout *layout, const CWParagraph *paragraph, uint32_t block_index,
                            const CWDocument *document, const size_t *next, size_t first_image,
                            size_t *page_index, float *cursor_y) {
    float left = layout->page.margin_left;
    float right = layout->page.width - layout->page.margin_right;
    float top = layout->page.margin_top;
    float bottom = layout->page.height - layout->page.margin_bottom;
    CWParagraphCursor cursor = {
        .length = paragraph->count ? strlen(paragraph->runs[0].text) : 0
    };
    normalize_cursor(&cursor, paragraph);
    size_t inline_id = next_inline_image(document, next, first_image);
    *cursor_y += paragraph->space_before;
    for (;;) {
        const CWTextStyle initial = cursor.run < paragraph->count ? paragraph->runs[cursor.run].style :
                                    (paragraph->count ? paragraph->runs[paragraph->count - 1].style :
                                     cw_text_style_default());
        float height = fmaxf(15, initial.font_size * 1.25f);
        CWParagraphCursor line_cursor = cursor;
        size_t line_image = inline_id;
        int hard_break, finished;
        for (;;) {
            if (*cursor_y > top && *cursor_y + height > bottom &&
                !advance_page(layout, page_index, cursor_y)) return 0;
            size_t line_start = layout->pages[*page_index].count;
            CWTextBand band;
            float after, clear_y;
            if (!next_text_band(layout, *page_index, *cursor_y, height, left, &band, &clear_y)) {
                if (clear_y > *cursor_y && clear_y + height <= bottom) *cursor_y = clear_y;
                else if (!advance_page(layout, page_index, cursor_y)) return 0;
                continue;
            }
            hard_break = finished = 0;
            int retry = 0;
            int has_inline = 0;
            float text_height = 15;
            do {
                float x = band.left;
                size_t start = layout->pages[*page_index].count;
                while (cursor.run < paragraph->count || inline_id != SIZE_MAX) {
                    const CWImage *image = inline_id == SIZE_MAX ? NULL :
                                           &document->blocks[inline_id].value.image;
                    if (image && (image->options.anchor_offset <= cursor.absolute ||
                                  cursor.run >= paragraph->count)) {
                        CWImageSize size = image_size(image, band.right - band.left, bottom - top);
                        if (size.outer_width > band.right - x + 0.001f && x > band.left) break;
                        if (size.outer_height > height) {
                            height = size.outer_height;
                            retry = 1;
                            break;
                        }
                        if (!place_image(layout, image, (uint32_t)inline_id, *page_index, size,
                                         x, *cursor_y)) return 0;
                        x += size.outer_width;
                        has_inline = 1;
                        if (!add_text_item(layout, *page_index, block_index, x, *cursor_y, 0,
                                           "", 0, cursor.absolute, &initial)) return 0;
                        CWLayoutPage *page = &layout->pages[*page_index];
                        page->items[page->count - 1].text_caret_only = 1;
                        inline_id = next_inline_image(document, next, next[inline_id]);
                        continue;
                    }
                    const CWRun *run = &paragraph->runs[cursor.run];
                    const char *text = run->text;
                    size_t offset = cursor.offset, end = offset;
                    if (text[offset] == '\n') {
                        if (line_start == layout->pages[*page_index].count) {
                            if (!add_empty_line(layout, *page_index, block_index, x, *cursor_y,
                                                cursor.absolute, &run->style)) return 0;
                            x += 12;
                        }
                        ++cursor.offset; ++cursor.absolute;
                        normalize_cursor(&cursor, paragraph);
                        hard_break = 1;
                        break;
                    }
                    int spaces = text[offset] == ' ' || text[offset] == '\t';
                    while (end < cursor.length && text[end] != '\n' &&
                           ((text[end] == ' ' || text[end] == '\t') == spaces)) ++end;
                    if (image) {
                        size_t distance = image->options.anchor_offset - cursor.absolute;
                        if (distance < end - offset) end = offset + distance;
                    }
                    float width = text_width(layout, text + offset, end - offset, &run->style);
                    float room = band.right - x;
                    if (!spaces && width > room && x > band.left) break;
                    if (!spaces && width > room && band.right < right) {
                        CWTextBand later;
                        float unused;
                        if (next_text_band(layout, *page_index, *cursor_y, height, band.right,
                                           &later, &unused) && later.right - later.left > room) break;
                    }
                    float run_height = run->style.font_size * 1.25f;
                    if (run_height > height) {
                        height = run_height;
                        retry = 1;
                        break;
                    }
                    text_height = fmaxf(text_height, run_height);
                    if (width > room && spaces) {
                        width = fmaxf(0, room);
                    } else if (width > room) {
                        size_t best = utf8_next(text, offset, end);
                        while (best < end) {
                            size_t next = utf8_next(text, best, end);
                            if (text_width(layout, text + offset, next - offset, &run->style) > room) break;
                            best = next;
                        }
                        end = best;
                        width = text_width(layout, text + offset, end - offset, &run->style);
                        if (room < right - left) width = fminf(room, width);
                    }
                    if (!add_text_item(layout, *page_index, block_index, x, *cursor_y, width,
                                       text + offset, end - offset, cursor.absolute, &run->style)) return 0;
                    x += width;
                    cursor.offset = end;
                    cursor.absolute += end - offset;
                    normalize_cursor(&cursor, paragraph);
                }
                if (retry) break;
                finished = cursor.run >= paragraph->count && inline_id == SIZE_MAX;
                if (finished && line_start == layout->pages[*page_index].count) {
                    if (!add_empty_line(layout, *page_index, block_index, x, *cursor_y,
                                        cursor.absolute, &initial)) return 0;
                    x += 12;
                }
                align_line(&layout->pages[*page_index], start, paragraph->alignment,
                           band.left, band.right - band.left, x - band.left);
                after = band.right;
            } while (!hard_break && !finished &&
                     next_text_band(layout, *page_index, *cursor_y, height, after, &band, &clear_y));
            if (!retry) {
                if (has_inline) {
                    CWLayoutPage *page = &layout->pages[*page_index];
                    for (size_t item_index = line_start; item_index < page->count; ++item_index) {
                        CWLayoutItem *item = &page->items[item_index];
                        float bottom_inset = item->type == CW_ITEM_IMAGE ?
                                             height - item->image_bounds.height : height - text_height;
                        item->y += fmaxf(0, bottom_inset);
                        if (item->type == CW_ITEM_IMAGE) item->image_bounds.y += fmaxf(0, bottom_inset);
                    }
                }
                break;
            }
            discard_text_line(&layout->pages[*page_index], line_start);
            cursor = line_cursor;
            inline_id = line_image;
        }
        *cursor_y += height;
        if (finished && !hard_break) break;
    }
    *cursor_y += paragraph->space_after;
    return 1;
}

static CWImageSize image_size(const CWImage *image, float max_width, float max_height) {
    const CWImageOptions *options = &image->options;
    double radians = fmod(options->rotation, 360.0) * (3.14159265358979323846 / 180.0);
    double cosine = fabs(cos(radians)), sine = fabs(sin(radians));
    double width = options->width, height = options->height;
    double outer_width = width * cosine + height * sine;
    double outer_height = height * cosine + width * sine;
    double scale = fmin(1, fmin(max_width / outer_width, max_height / outer_height));
    return (CWImageSize){(float)(width * scale), (float)(height * scale),
                         (float)(outer_width * scale), (float)(outer_height * scale)};
}

static float clamp_position(float value, float low, float high) {
    return fminf(fmaxf(value, low), fmaxf(low, high));
}

static int place_image(CWLayout *layout, const CWImage *image, uint32_t block, size_t page,
                       CWImageSize size, float x, float y) {
    CWLayoutItem *item = layout_add_item(layout, page);
    if (!item) return 0;
    item->type = CW_ITEM_IMAGE;
    item->x = x + (size.outer_width - size.width) * 0.5f;
    item->y = y + (size.outer_height - size.height) * 0.5f;
    item->width = size.width;
    item->height = size.height;
    item->image_bounds = (CWRect){x, y, size.outer_width, size.outer_height};
    item->image = image->options;
    item->resource = cw_strdup(image->resource);
    item->image_description = cw_strdup(image->description);
    item->image_metadata = cw_strdup(image->metadata);
    if (image->data_size) {
        uint8_t *data = (uint8_t *)malloc(image->data_size);
        if (!data) return 0;
        memcpy(data, image->data, image->data_size);
        item->image_data = data;
        item->image_data_size = image->data_size;
    }
    item->block_index = block;
    return item->resource && item->image_description && item->image_metadata;
}

static int layout_floating_image(CWLayout *layout, const CWImage *image, uint32_t block,
                                 size_t page, float anchor_y) {
    CWImageOptions options = image->options;
    int fixed = options.placement == CW_IMAGE_ON_PAGE;
    float left = fixed ? 0 : layout->page.margin_left;
    float right = layout->page.width - (fixed ? 0 : layout->page.margin_right);
    float top = fixed ? 0 : layout->page.margin_top;
    float bottom = layout->page.height - (fixed ? 0 : layout->page.margin_bottom);
    CWImageSize size = image_size(image, right - left, bottom - top);
    float x = clamp_position(options.x + (size.width - size.outer_width) * 0.5f,
                             left, right - size.outer_width);
    float y = clamp_position(anchor_y + options.y + (size.height - size.outer_height) * 0.5f,
                             fixed ? top : fminf(anchor_y, bottom - size.outer_height),
                             bottom - size.outer_height);
    return place_image(layout, image, block, page, size, x, y);
}

static int layout_flow_image(CWLayout *layout, const CWImage *image, uint32_t block,
                             size_t *page, float *cursor_y) {
    float left = layout->page.margin_left, top = layout->page.margin_top;
    float width = layout->page.width - left - layout->page.margin_right;
    float bottom = layout->page.height - layout->page.margin_bottom;
    CWImageSize size = image_size(image, width, bottom - top);
    for (;;) {
        float next;
        float limit = full_width_limit(layout, *page, *cursor_y, size.outer_height, &next);
        if (next == *cursor_y && limit - *cursor_y >= size.outer_height - 0.001f) break;
        if (next > *cursor_y && next + size.outer_height <= bottom) *cursor_y = next;
        else if (!advance_page(layout, page, cursor_y)) return 0;
    }
    float x = left + alignment_offset(image->options.alignment, size.outer_width, width);
    if (!place_image(layout, image, block, *page, size, x, *cursor_y)) return 0;
    *cursor_y += size.outer_height + image->options.spacing;
    return 1;
}

typedef struct {
    CWCellLine *lines;
    size_t count;
    size_t capacity;
} CWCellLayout;

typedef struct {
    size_t lines;
    float line_height;
} CWRowLayout;

static int cell_space(char character) {
    return character == ' ' || character == '\t';
}

static float cell_range_width(const CWLayout *layout, const CWCell *cell, size_t start, size_t end) {
    size_t position = 0;
    float width = 0.0f;
    for (size_t index = 0; index < cell->paragraph.count && position < end; ++index) {
        const CWRun *run = &cell->paragraph.runs[index];
        size_t run_end = position + strlen(run->text);
        size_t first = start > position ? start : position;
        size_t last = end < run_end ? end : run_end;
        if (first < last) width += text_width(layout, cell->text + first, last - first, &run->style);
        position = run_end;
    }
    return width;
}

/* Preserve whitespace and hard breaks in the source ranges. A word longer
   than a cell falls back to a break at a UTF-8 character boundary. */
static size_t cell_line_end(const CWLayout *layout, const CWCell *cell,
                            size_t start, size_t end, float available) {
    const char *text = cell->text;
    size_t cursor = start;
    while (cursor < end) {
        int spaces = cell_space(text[cursor]);
        size_t next = cursor;
        do { next = utf8_next(text, next, end); }
        while (next < end && cell_space(text[next]) == spaces);
        if (cell_range_width(layout, cell, start, next) > available) {
            if (cursor > start) return spaces ? next : cursor;
            size_t fitting = utf8_next(text, cursor, next);
            while (fitting < next) {
                size_t candidate = utf8_next(text, fitting, next);
                if (cell_range_width(layout, cell, start, candidate) > available)
                    break;
                fitting = candidate;
            }
            return fitting;
        }
        cursor = next;
    }
    return end;
}

static int wrap_cell(const CWLayout *layout, const CWCell *cell, float width, CWCellLayout *result) {
    float available = width - 2.0f * CW_CELL_PADDING_X;
    if (available < 1.0f) available = 1.0f;
    size_t start = 0;
    for (;;) {
        size_t hard_end = start + strcspn(cell->text + start, "\n");
        do {
            size_t end = cell_line_end(layout, cell, start, hard_end, available);
            if (result->count == result->capacity) {
                size_t capacity = result->capacity ? result->capacity * 2 : 4;
                CWCellLine *lines = (CWCellLine *)realloc(result->lines, capacity * sizeof(*lines));
                if (!lines) return 0;
                result->lines = lines;
                result->capacity = capacity;
            }
            float advance = cell_range_width(layout, cell, start, end);
            float width = advance < available ? advance : available;
            result->lines[result->count++] = (CWCellLine){
                .offset = start, .length = end - start, .width = width,
                .x = alignment_offset(cell->paragraph.alignment, width, available)
            };
            start = end;
        } while (start < hard_end);
        if (!cell->text[start]) return 1;
        ++start;
    }
}

static int add_cell_line_runs(const CWLayout *layout, const CWCell *cell, CWCellLine *line) {
    if (!line->length) return 1;
    CWCellTextRun *runs = NULL;
    size_t capacity = 0;
    size_t position = 0, end = line->offset + line->length;
    float x = 0.0f;
    for (size_t index = 0; index < cell->paragraph.count && position < end; ++index) {
        const CWRun *source = &cell->paragraph.runs[index];
        size_t run_end = position + strlen(source->text);
        size_t first = line->offset > position ? line->offset : position;
        size_t last = end < run_end ? end : run_end;
        if (first < last) {
            if (line->run_count == capacity) {
                capacity = capacity ? capacity * 2 : 4;
                CWCellTextRun *expanded = (CWCellTextRun *)realloc(runs, capacity * sizeof(*runs));
                if (!expanded) return 0;
                runs = expanded;
                line->runs = runs;
            }
            float width = text_width(layout, cell->text + first, last - first, &source->style);
            if (x + width > line->width) width = line->width - x;
            CWCellTextRun *run = &runs[line->run_count++];
            *run = (CWCellTextRun){first, last - first, x, width, style_copy(source->style)};
            if (!run->style.font_family) return 0;
            x += width;
        }
        position = run_end;
    }
    return 1;
}

static float table_row_height(CWRowLayout row, size_t line_count) {
    float height = (float)line_count * row.line_height + 2.0f * CW_CELL_PADDING_Y;
    return height > 26.0f ? height : 26.0f;
}

static int add_table_row(CWLayout *layout, const CWTable *table, uint32_t block_index,
                         size_t row, size_t page_index, float y, const float *widths,
                         const CWCellLayout *cells, CWRowLayout geometry, size_t start, size_t count) {
    size_t column;
    float x = layout->page.margin_left;
    float height = table_row_height(geometry, count);
    for (column = 0; column < table->columns; ++column) {
        size_t index = row * table->columns + column;
        const CWCell *cell = &table->cells[index];
        const CWCellLayout *wrap = &cells[index];
        CWLayoutItem *item = layout_add_item(layout, page_index);
        if (!item) return 0;
        item->type = CW_ITEM_TABLE_CELL;
        item->x = x; item->y = y; item->width = widths[column]; item->height = height;
        item->cell_line_height = geometry.line_height;
        if (start < wrap->count) {
            size_t remaining = wrap->count - start;
            size_t length = count < remaining ? count : remaining;
            const CWCellLine *first = &wrap->lines[start];
            const CWCellLine *last = &first[length - 1];
            CWCellLine *copy = (CWCellLine *)malloc(length * sizeof(*copy));
            if (!copy) return 0;
            memcpy(copy, first, length * sizeof(*copy));
            item->cell_lines = copy;
            item->cell_line_count = length;
            for (size_t line = 0; line < length; ++line) {
                if (!add_cell_line_runs(layout, cell, &copy[line])) return 0;
            }
            item->text_offset = first->offset;
            item->text = cw_strndup(cell->text + first->offset, last->offset + last->length - first->offset);
        } else {
            item->text_offset = strlen(cell->text);
            item->text = cw_strdup("");
        }
        item->style = style_copy(style_at(&cell->paragraph, item->text_offset));
        item->fill = cell->fill;
        item->block_index = block_index;
        item->row = (uint32_t)row; item->column = (uint32_t)column;
        if (!item->text || !item->style.font_family) return 0;
        x += widths[column];
    }
    return 1;
}

static int layout_table(CWLayout *layout, const CWTable *table, uint32_t block_index,
                        size_t *page_index, float *cursor_y) {
    float available = layout->page.width - layout->page.margin_left - layout->page.margin_right;
    float bottom = layout->page.height - layout->page.margin_bottom;
    float top = layout->page.margin_top;
    float sum = 0.0f;
    float *widths = (float *)calloc(table->columns, sizeof(float));
    size_t cell_count = table->rows * table->columns;
    CWCellLayout *cells = (CWCellLayout *)calloc(cell_count, sizeof(*cells));
    CWRowLayout *rows = (CWRowLayout *)calloc(table->rows, sizeof(*rows));
    size_t row, column;
    int success = 0;
    if (!widths || !cells || !rows) goto done;
    for (column = 0; column < table->columns; ++column) {
        widths[column] = table->column_widths[column] > 0.0f ? table->column_widths[column] : 1.0f;
        sum += widths[column];
    }
    for (column = 0; column < table->columns; ++column) widths[column] *= available / sum;
    float header_height = 0.0f;
    for (row = 0; row < table->rows; ++row) {
        rows[row].line_height = 15.0f;
        for (column = 0; column < table->columns; ++column) {
            size_t index = row * table->columns + column;
            if (!wrap_cell(layout, &table->cells[index], widths[column], &cells[index])) goto done;
            if (cells[index].count > rows[row].lines) rows[row].lines = cells[index].count;
            const CWParagraph *paragraph = &table->cells[index].paragraph;
            for (size_t run = 0; run < paragraph->count; ++run) {
                float height = paragraph->runs[run].style.font_size * 1.25f;
                if (height > rows[row].line_height) rows[row].line_height = height;
            }
        }
        if (row < table->header_rows) header_height += table_row_height(rows[row], rows[row].lines);
    }

    for (row = 0; row < table->rows; ++row) {
        CWRowLayout geometry = rows[row];
        size_t start = 0;
        while (start < geometry.lines) {
            size_t count = geometry.lines - start;
            float desired = table_row_height(geometry, count);
            float minimum = table_row_height(geometry, 1);
            float needed = desired <= bottom - top ? desired : minimum;
            int continued = 0;
            float limit;
            for (;;) {
                float next;
                limit = full_width_limit(layout, *page_index, *cursor_y, needed, &next);
                if (limit - *cursor_y >= needed ||
                    (*cursor_y == top && needed > bottom - top && limit == bottom)) break;
                if (next > *cursor_y && next + needed <= bottom) {
                    *cursor_y = next;
                } else {
                    if (!advance_page(layout, page_index, cursor_y)) goto done;
                    continued = 1;
                }
            }
            if (continued && row >= table->header_rows && header_height + needed <= limit - *cursor_y) {
                for (size_t header = 0; header < table->header_rows; ++header) {
                    if (!add_table_row(layout, table, block_index, header, *page_index, *cursor_y,
                                       widths, cells, rows[header], 0, rows[header].lines)) goto done;
                    *cursor_y += table_row_height(rows[header], rows[header].lines);
                }
            }
            if (desired > limit - *cursor_y) {
                float room = limit - *cursor_y - 2.0f * CW_CELL_PADDING_Y;
                size_t fitting = room >= geometry.line_height ? (size_t)(room / geometry.line_height) : 1;
                if (fitting < count) count = fitting;
            }
            if (!add_table_row(layout, table, block_index, row, *page_index, *cursor_y,
                               widths, cells, geometry, start, count)) goto done;
            *cursor_y += table_row_height(geometry, count);
            start += count;
        }
    }
    *cursor_y += 10.0f;
    success = 1;
done:
    if (cells) {
        for (size_t index = 0; index < cell_count; ++index) free(cells[index].lines);
    }
    free(cells);
    free(rows);
    free(widths);
    return success;
}

static int layout_anchored_images(CWLayout *layout, const CWDocument *document,
                                  const size_t *next, size_t first, float space_before,
                                  size_t *page, float *y) {
    if (first == SIZE_MAX) return 1;
    for (size_t id = first; id != SIZE_MAX; id = next[id]) {
        const CWImage *image = &document->blocks[id].value.image;
        if (image->options.placement == CW_IMAGE_IN_FLOW &&
            !layout_flow_image(layout, image, (uint32_t)id, page, y)) return 0;
    }
    float top = layout->page.margin_top;
    float bottom = layout->page.height - layout->page.margin_bottom;
    float width = layout->page.width - layout->page.margin_left - layout->page.margin_right;
    float needed = 15;
    int has_floating = 0;
    for (size_t id = first; id != SIZE_MAX; id = next[id]) {
        const CWImage *image = &document->blocks[id].value.image;
        if (image->options.placement != CW_IMAGE_WITH_TEXT) continue;
        has_floating = 1;
        if (image->options.wrap != CW_IMAGE_AROUND && image->options.wrap != CW_IMAGE_ABOVE_BELOW) continue;
        CWImageSize size = image_size(image, width, bottom - top);
        needed = fmaxf(needed, image->options.y + (size.outer_height + size.height) * 0.5f);
    }
    if (has_floating && *y > top && *y + space_before + needed > bottom &&
        !advance_page(layout, page, y)) return 0;
    for (size_t id = first; id != SIZE_MAX; id = next[id]) {
        const CWImage *image = &document->blocks[id].value.image;
        if (image->options.placement == CW_IMAGE_WITH_TEXT &&
            !layout_floating_image(layout, image, (uint32_t)id, *page, *y + space_before)) return 0;
    }
    return 1;
}

CWLayout *cw_document_layout(const CWDocument *document) {
    size_t block_index, page_index = 0;
    if (!document) return NULL;
    CWLayout *layout = (CWLayout *)calloc(1, sizeof(*layout));
    if (!layout) return NULL;
    layout->page = document->page;
    layout->measure_text = document->measure_text;
    size_t *anchors = NULL, *next_image = NULL;
    if (!layout_add_page(layout)) goto fail;
    if (document->count) {
        anchors = (size_t *)malloc(document->count * sizeof(*anchors));
        next_image = (size_t *)malloc(document->count * sizeof(*next_image));
        if (!anchors || !next_image) goto fail;
        for (size_t index = 0; index < document->count; ++index) anchors[index] = SIZE_MAX;
    }
    for (size_t index = document->count; index > 0; --index) {
        const CWBlock *block = &document->blocks[index - 1];
        if (block->type != CW_BLOCK_IMAGE) continue;
        const CWImage *image = &block->value.image;
        CWImageOptions options = image->options;
        if (options.placement == CW_IMAGE_ON_PAGE) {
            if (!layout_ensure_page(layout, options.page) ||
                !layout_floating_image(layout, image, (uint32_t)(index - 1), options.page, 0)) goto fail;
        } else if (options.anchor != SIZE_MAX) {
            size_t *slot = &anchors[options.anchor];
            if (options.placement == CW_IMAGE_INLINE) {
                while (*slot != SIZE_MAX) {
                    CWImageOptions following = document->blocks[*slot].value.image.options;
                    if (following.placement == CW_IMAGE_INLINE &&
                        following.anchor_offset >= options.anchor_offset) break;
                    slot = &next_image[*slot];
                }
            }
            next_image[index - 1] = *slot;
            *slot = index - 1;
        }
    }
    float cursor_y = layout->page.margin_top;
    for (block_index = 0; block_index < document->count; ++block_index) {
        const CWBlock *block = &document->blocks[block_index];
        float space = block->type == CW_BLOCK_PARAGRAPH ? block->value.paragraph.space_before : 0;
        if (!layout_anchored_images(layout, document, next_image, anchors[block_index], space,
                                     &page_index, &cursor_y)) goto fail;
        int ok = 1;
        if (block->type == CW_BLOCK_PARAGRAPH)
            ok = layout_paragraph(layout, &block->value.paragraph, (uint32_t)block_index,
                                  document, next_image, anchors[block_index],
                                  &page_index, &cursor_y);
        else if (block->type == CW_BLOCK_IMAGE &&
                 block->value.image.options.placement == CW_IMAGE_IN_FLOW &&
                 block->value.image.options.anchor == SIZE_MAX)
            ok = layout_flow_image(layout, &block->value.image, (uint32_t)block_index,
                                   &page_index, &cursor_y);
        else if (block->type == CW_BLOCK_TABLE)
            ok = layout_table(layout, &block->value.table, (uint32_t)block_index,
                              &page_index, &cursor_y);
        if (!ok) goto fail;
    }
    free(anchors);
    free(next_image);
    return layout;
fail:
    free(anchors);
    free(next_image);
    cw_layout_destroy(layout);
    return NULL;
}

void cw_layout_destroy(CWLayout *layout) {
    size_t page_index, item_index;
    if (!layout) return;
    for (page_index = 0; page_index < layout->count; ++page_index) {
        CWLayoutPage *page = &layout->pages[page_index];
        for (item_index = 0; item_index < page->count; ++item_index) {
            CWLayoutItem *item = &page->items[item_index];
            free((void *)item->text);
            free((void *)item->resource);
            free((void *)item->image_description);
            free((void *)item->image_metadata);
            free((void *)item->image_data);
            for (size_t line = 0; line < item->cell_line_count; ++line) {
                const CWCellLine *span = &item->cell_lines[line];
                for (size_t run = 0; run < span->run_count; ++run)
                    free((void *)span->runs[run].style.font_family);
                free((void *)span->runs);
            }
            free((void *)item->cell_lines);
            style_dispose(&item->style);
        }
        free(page->items);
    }
    free(layout->pages);
    free(layout);
}

size_t cw_layout_page_count(const CWLayout *layout) { return layout ? layout->count : 0; }
CWPageSetup cw_layout_page_setup(const CWLayout *layout) {
    return layout ? layout->page : cw_page_setup_letter();
}
size_t cw_layout_item_count(const CWLayout *layout, size_t page_index) {
    return layout && page_index < layout->count ? layout->pages[page_index].count : 0;
}
const CWLayoutItem *cw_layout_item(const CWLayout *layout, size_t page_index, size_t item_index) {
    if (!layout || page_index >= layout->count || item_index >= layout->pages[page_index].count)
        return NULL;
    return &layout->pages[page_index].items[item_index];
}

int cw_layout_text_target_at(const CWLayout *layout, size_t page_index,
                             float x, float y, CWTextTarget *target) {
    if (!target) return 0;
    size_t count = cw_layout_item_count(layout, page_index);
    while (count > 0) {
        const CWLayoutItem *item = cw_layout_item(layout, page_index, --count);
        if (x >= item->x && x < item->x + item->width &&
            y >= item->y && y < item->y + item->height) {
            if (item->type == CW_ITEM_IMAGE) return 0;
            *target = (CWTextTarget){item->type, item->block_index, item->row, item->column};
            return 1;
        }
    }
    return 0;
}
