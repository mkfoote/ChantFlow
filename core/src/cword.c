#include "cword/cword.h"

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
    float width;
    float height;
    CWAlignment alignment;
} CWImage;

typedef struct {
    char *text;
    CWTextStyle style;
    CWColor fill;
} CWCell;

typedef struct {
    size_t rows;
    size_t columns;
    size_t header_rows;
    float *column_widths;
    CWCell *cells;
} CWTable;

typedef enum { CW_BLOCK_PARAGRAPH, CW_BLOCK_IMAGE, CW_BLOCK_TABLE } CWBlockType;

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
    CWLayoutPage *pages;
    size_t count;
    size_t capacity;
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
    for (index = 0; index < table->rows * table->columns; ++index) {
        free(table->cells[index].text);
        style_dispose(&table->cells[index].style);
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
        else if (block->type == CW_BLOCK_IMAGE) free(block->value.image.resource);
        else if (block->type == CW_BLOCK_TABLE) table_dispose(&block->value.table);
    }
    free(document->blocks);
    free(document);
}

void cw_document_set_page_setup(CWDocument *document, CWPageSetup setup) {
    if (!document || setup.width <= 0.0f || setup.height <= 0.0f) return;
    document->page = setup;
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

int cw_paragraph_append_text(CWDocument *document, size_t block_index,
                             const char *utf8, CWTextStyle style) {
    CWParagraph *paragraph = get_paragraph(document, block_index);
    CWRun *run;
    if (!paragraph || !utf8 || !paragraph_reserve(paragraph, paragraph->count + 1)) return 0;
    run = &paragraph->runs[paragraph->count];
    run->text = cw_strdup(utf8);
    run->style = style_copy(style);
    if (!run->text || !run->style.font_family) {
        free(run->text);
        style_dispose(&run->style);
        return 0;
    }
    paragraph->count++;
    return 1;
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

size_t cw_document_append_image(CWDocument *document, const char *resource,
                                float width, float height, CWAlignment alignment) {
    CWBlock *block;
    if (!document || !resource || width <= 0.0f || height <= 0.0f ||
        !reserve_blocks(document, document->count + 1)) return SIZE_MAX;
    block = &document->blocks[document->count];
    memset(block, 0, sizeof(*block));
    block->type = CW_BLOCK_IMAGE;
    block->value.image.resource = cw_strdup(resource);
    block->value.image.width = width;
    block->value.image.height = height;
    block->value.image.alignment = alignment;
    if (!block->value.image.resource) return SIZE_MAX;
    return document->count++;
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
        table->cells[index].style = style_copy(cw_text_style_default());
        table->cells[index].fill = (CWColor){255, 255, 255, 255};
    }
    return document->count++;
}

int cw_table_set_cell(CWDocument *document, size_t block_index, size_t row, size_t column,
                      const char *utf8, CWTextStyle style, CWColor fill) {
    CWTable *table;
    CWCell *cell;
    char *copy;
    CWTextStyle copied_style;
    if (!document || block_index >= document->count ||
        document->blocks[block_index].type != CW_BLOCK_TABLE || !utf8) return 0;
    table = &document->blocks[block_index].value.table;
    if (row >= table->rows || column >= table->columns) return 0;
    copy = cw_strdup(utf8);
    copied_style = style_copy(style);
    if (!copy || !copied_style.font_family) { free(copy); style_dispose(&copied_style); return 0; }
    cell = &table->cells[row * table->columns + column];
    free(cell->text);
    style_dispose(&cell->style);
    cell->text = copy;
    cell->style = copied_style;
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

static float text_width(const char *text, size_t length, const CWTextStyle *style) {
    float weight = style->bold ? 0.57f : 0.53f;
    return (float)utf8_codepoints(text, length) * style->font_size * weight;
}

static size_t utf8_next(const char *text, size_t offset, size_t length) {
    size_t next = offset + 1;
    while (next < length && ((unsigned char)text[next] & 0xc0u) == 0x80u) ++next;
    return next;
}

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
    for (index = start; index < page->count; ++index) page->items[index].x += offset;
}

static int add_text_item(CWLayout *layout, size_t page_index, uint32_t block_index,
                         float x, float y, const char *text, size_t length,
                         const CWTextStyle *style) {
    CWLayoutItem *item = layout_add_item(layout, page_index);
    if (!item) return 0;
    item->type = CW_ITEM_TEXT;
    item->x = x;
    item->y = y;
    item->width = text_width(text, length, style);
    item->height = style->font_size * 1.25f;
    item->text = cw_strndup(text, length);
    item->style = style_copy(*style);
    item->block_index = block_index;
    return item->text && item->style.font_family;
}

static int layout_paragraph(CWLayout *layout, const CWParagraph *paragraph, uint32_t block_index,
                            size_t *page_index, float *cursor_y) {
    float left = layout->page.margin_left;
    float available = layout->page.width - layout->page.margin_left - layout->page.margin_right;
    float bottom = layout->page.height - layout->page.margin_bottom;
    float x = left, line_height = 15.0f;
    size_t line_start = layout->pages[*page_index].count;
    size_t run_index;
    *cursor_y += paragraph->space_before;
    if (*cursor_y + line_height > bottom) {
        if (!layout_add_page(layout)) return 0;
        ++*page_index;
        *cursor_y = layout->page.margin_top;
        line_start = 0;
    }
    for (run_index = 0; run_index < paragraph->count; ++run_index) {
        const CWRun *run = &paragraph->runs[run_index];
        const char *text = run->text;
        size_t length = strlen(text), offset = 0;
        float run_height = run->style.font_size * 1.25f;
        if (run_height > line_height) line_height = run_height;
        while (offset < length) {
            size_t end = offset;
            int whitespace = text[offset] == ' ' || text[offset] == '\t';
            if (text[offset] == '\n') {
                align_line(&layout->pages[*page_index], line_start, paragraph->alignment,
                           left, available, x - left);
                *cursor_y += line_height;
                x = left; line_height = run_height; ++offset;
                if (*cursor_y + line_height > bottom) {
                    if (!layout_add_page(layout)) return 0;
                    ++*page_index; *cursor_y = layout->page.margin_top;
                }
                line_start = layout->pages[*page_index].count;
                continue;
            }
            while (end < length && text[end] != '\n' &&
                   ((text[end] == ' ' || text[end] == '\t') == whitespace)) ++end;
            while (offset < end) {
                size_t piece_end = end;
                float width = text_width(text + offset, piece_end - offset, &run->style);
                if (x > left && !whitespace && x + width > left + available) {
                    align_line(&layout->pages[*page_index], line_start, paragraph->alignment,
                               left, available, x - left);
                    *cursor_y += line_height; x = left; line_height = run_height;
                    if (*cursor_y + line_height > bottom) {
                        if (!layout_add_page(layout)) return 0;
                        ++*page_index; *cursor_y = layout->page.margin_top;
                    }
                    line_start = layout->pages[*page_index].count;
                }
                if (x == left && whitespace) { offset = piece_end; continue; }
                if (width > available) {
                    size_t probe = offset, best = offset;
                    while (probe < piece_end) {
                        size_t next = utf8_next(text, probe, piece_end);
                        if (text_width(text + offset, next - offset, &run->style) > available) break;
                        best = next; probe = next;
                    }
                    if (best == offset) best = utf8_next(text, offset, piece_end);
                    piece_end = best;
                    width = text_width(text + offset, piece_end - offset, &run->style);
                }
                if (!add_text_item(layout, *page_index, block_index, x, *cursor_y,
                                   text + offset, piece_end - offset, &run->style)) return 0;
                x += width;
                offset = piece_end;
                if (offset < end) {
                    align_line(&layout->pages[*page_index], line_start, paragraph->alignment,
                               left, available, x - left);
                    *cursor_y += line_height; x = left; line_height = run_height;
                    if (*cursor_y + line_height > bottom) {
                        if (!layout_add_page(layout)) return 0;
                        ++*page_index; *cursor_y = layout->page.margin_top;
                    }
                    line_start = layout->pages[*page_index].count;
                }
            }
        }
    }
    align_line(&layout->pages[*page_index], line_start, paragraph->alignment,
               left, available, x - left);
    *cursor_y += line_height + paragraph->space_after;
    return 1;
}

static int layout_image(CWLayout *layout, const CWImage *image, uint32_t block_index,
                        size_t *page_index, float *cursor_y) {
    float available = layout->page.width - layout->page.margin_left - layout->page.margin_right;
    float usable_height = layout->page.height - layout->page.margin_top - layout->page.margin_bottom;
    float width = image->width, height = image->height, x;
    float bottom = layout->page.height - layout->page.margin_bottom;
    CWLayoutItem *item;
    if (width > available) { height *= available / width; width = available; }
    if (height > usable_height) { width *= usable_height / height; height = usable_height; }
    if (*cursor_y + height > bottom) {
        if (!layout_add_page(layout)) return 0;
        ++*page_index; *cursor_y = layout->page.margin_top;
    }
    x = layout->page.margin_left + alignment_offset(image->alignment, width, available);
    item = layout_add_item(layout, *page_index);
    if (!item) return 0;
    item->type = CW_ITEM_IMAGE;
    item->x = x; item->y = *cursor_y; item->width = width; item->height = height;
    item->resource = cw_strdup(image->resource);
    item->block_index = block_index;
    *cursor_y += height + 10.0f;
    return item->resource != NULL;
}

static float cell_row_height(const CWTable *table, size_t row, const float *widths) {
    size_t column;
    float height = 26.0f;
    for (column = 0; column < table->columns; ++column) {
        const CWCell *cell = &table->cells[row * table->columns + column];
        float usable = widths[column] - 12.0f;
        float text = text_width(cell->text, strlen(cell->text), &cell->style);
        size_t lines = usable > 1.0f ? (size_t)(text / usable) + 1 : 1;
        float candidate = (float)lines * cell->style.font_size * 1.25f + 10.0f;
        if (candidate > height) height = candidate;
    }
    return height;
}

static int add_table_row(CWLayout *layout, const CWTable *table, uint32_t block_index,
                         size_t row, size_t page_index, float y, const float *widths, float height) {
    size_t column;
    float x = layout->page.margin_left;
    for (column = 0; column < table->columns; ++column) {
        const CWCell *cell = &table->cells[row * table->columns + column];
        CWLayoutItem *item = layout_add_item(layout, page_index);
        if (!item) return 0;
        item->type = CW_ITEM_TABLE_CELL;
        item->x = x; item->y = y; item->width = widths[column]; item->height = height;
        item->text = cw_strdup(cell->text);
        item->style = style_copy(cell->style);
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
    float sum = 0.0f;
    float *widths = (float *)calloc(table->columns, sizeof(float));
    size_t row, column;
    if (!widths) return 0;
    for (column = 0; column < table->columns; ++column) sum += table->column_widths[column];
    if (sum <= 0.0f) sum = (float)table->columns;
    for (column = 0; column < table->columns; ++column) {
        float weight = table->column_widths[column] > 0.0f ? table->column_widths[column] : 1.0f;
        widths[column] = available * weight / sum;
    }
    for (row = 0; row < table->rows; ++row) {
        float height = cell_row_height(table, row, widths);
        if (*cursor_y + height > bottom && *cursor_y > layout->page.margin_top) {
            size_t header;
            if (!layout_add_page(layout)) { free(widths); return 0; }
            ++*page_index; *cursor_y = layout->page.margin_top;
            for (header = 0; header < table->header_rows && header < row; ++header) {
                float header_height = cell_row_height(table, header, widths);
                if (!add_table_row(layout, table, block_index, header, *page_index,
                                   *cursor_y, widths, header_height)) { free(widths); return 0; }
                *cursor_y += header_height;
            }
        }
        if (!add_table_row(layout, table, block_index, row, *page_index,
                           *cursor_y, widths, height)) { free(widths); return 0; }
        *cursor_y += height;
    }
    *cursor_y += 10.0f;
    free(widths);
    return 1;
}

CWLayout *cw_document_layout(const CWDocument *document) {
    CWLayout *layout;
    size_t block_index, page_index = 0;
    float cursor_y;
    if (!document) return NULL;
    layout = (CWLayout *)calloc(1, sizeof(*layout));
    if (!layout) return NULL;
    layout->page = document->page;
    if (!layout_add_page(layout)) { cw_layout_destroy(layout); return NULL; }
    cursor_y = layout->page.margin_top;
    for (block_index = 0; block_index < document->count; ++block_index) {
        const CWBlock *block = &document->blocks[block_index];
        int ok = 0;
        if (block->type == CW_BLOCK_PARAGRAPH)
            ok = layout_paragraph(layout, &block->value.paragraph, (uint32_t)block_index,
                                  &page_index, &cursor_y);
        else if (block->type == CW_BLOCK_IMAGE)
            ok = layout_image(layout, &block->value.image, (uint32_t)block_index,
                              &page_index, &cursor_y);
        else if (block->type == CW_BLOCK_TABLE)
            ok = layout_table(layout, &block->value.table, (uint32_t)block_index,
                              &page_index, &cursor_y);
        if (!ok) { cw_layout_destroy(layout); return NULL; }
    }
    return layout;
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
