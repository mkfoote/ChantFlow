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
    float width;
    float height;
    CWAlignment alignment;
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

struct CWTextEdit {
    CWDocument *document;
    CWTextTarget target;
    CWParagraph paragraph;
    char *text;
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

static int replace_staged_text(CWTextEdit *edit, size_t start, size_t end,
                               const char *text, size_t inserted_length) {
    size_t old_length = strlen(edit->text);
    size_t retained_length = old_length - (end - start);
    if (inserted_length >= SIZE_MAX - retained_length) return 0;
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
    CWLayout *layout = cw_document_layout(edit->document);
    if (layout && commit) {
        edit->paragraph = previous;
        if (cell) edit->text = previous_text;
    } else {
        *paragraph = previous;
        if (cell) cell->text = previous_text;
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
    for (index = start; index < page->count; ++index) page->items[index].x += offset;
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

/* A later, larger run may make an already-started line too tall to fit. Move
   the whole line before placing the new run. */
static int paragraph_line_room(CWLayout *layout, size_t *page, size_t *line_start,
                               float *y, float height) {
    float top = layout->page.margin_top;
    float bottom = layout->page.height - layout->page.margin_bottom;
    if (*y <= top || *y + height <= bottom) return 1;
    size_t previous = *page;
    if (!layout_add_page(layout)) return 0;
    ++*page;
    for (size_t index = *line_start; index < layout->pages[previous].count; ++index) {
        CWLayoutItem *destination = layout_add_item(layout, *page);
        if (!destination) return 0;
        CWLayoutItem *source = &layout->pages[previous].items[index];
        *destination = *source;
        destination->y = top;
        memset(source, 0, sizeof(*source));
    }
    layout->pages[previous].count = *line_start;
    *line_start = 0;
    *y = top;
    return 1;
}

static int layout_paragraph(CWLayout *layout, const CWParagraph *paragraph, uint32_t block_index,
                            size_t *page_index, float *cursor_y) {
    float left = layout->page.margin_left;
    float available = layout->page.width - layout->page.margin_left - layout->page.margin_right;
    float x = left, line_height = 15.0f;
    size_t line_start = layout->pages[*page_index].count;
    size_t run_index, run_start = 0;
    CWTextStyle last_style = cw_text_style_default();
    *cursor_y += paragraph->space_before;
    for (run_index = 0; run_index < paragraph->count; ++run_index) {
        const CWRun *run = &paragraph->runs[run_index];
        const char *text = run->text;
        size_t length = strlen(text), offset = 0;
        last_style = run->style;
        float run_height = run->style.font_size * 1.25f;
        while (offset < length) {
            size_t end = offset;
            int whitespace = text[offset] == ' ' || text[offset] == '\t';
            if (text[offset] == '\n') {
                if (line_start == layout->pages[*page_index].count) {
                    if (run_height > line_height) line_height = run_height;
                    if (!paragraph_line_room(layout, page_index, &line_start, cursor_y, line_height))
                        return 0;
                    if (!add_empty_line(layout, *page_index, block_index, left, *cursor_y,
                                        run_start + offset, &run->style)) return 0;
                    x += 12.0f;
                }
                align_line(&layout->pages[*page_index], line_start, paragraph->alignment,
                           left, available, x - left);
                *cursor_y += line_height;
                x = left; line_height = 15.0f; ++offset;
                line_start = layout->pages[*page_index].count;
                continue;
            }
            while (end < length && text[end] != '\n' &&
                   ((text[end] == ' ' || text[end] == '\t') == whitespace)) ++end;
            while (offset < end) {
                size_t piece_end = end;
                float width = text_width(layout, text + offset, piece_end - offset, &run->style);
                if (x > left && !whitespace && x + width > left + available) {
                    align_line(&layout->pages[*page_index], line_start, paragraph->alignment,
                               left, available, x - left);
                    *cursor_y += line_height; x = left; line_height = 15.0f;
                    line_start = layout->pages[*page_index].count;
                }
                if (whitespace && x + width > left + available) {
                    width = left + available > x ? left + available - x : 0.0f;
                } else if (width > available) {
                    size_t probe = offset, best = offset;
                    while (probe < piece_end) {
                        size_t next = utf8_next(text, probe, piece_end);
                        if (text_width(layout, text + offset, next - offset, &run->style) > available) break;
                        best = next; probe = next;
                    }
                    if (best == offset) best = utf8_next(text, offset, piece_end);
                    piece_end = best;
                    width = text_width(layout, text + offset, piece_end - offset, &run->style);
                }
                if (run_height > line_height) line_height = run_height;
                if (!paragraph_line_room(layout, page_index, &line_start, cursor_y, line_height)) return 0;
                if (!add_text_item(layout, *page_index, block_index, x, *cursor_y, width,
                                   text + offset, piece_end - offset, run_start + offset,
                                   &run->style)) return 0;
                x += width;
                offset = piece_end;
                if (offset < end) {
                    align_line(&layout->pages[*page_index], line_start, paragraph->alignment,
                               left, available, x - left);
                    *cursor_y += line_height; x = left; line_height = 15.0f;
                    line_start = layout->pages[*page_index].count;
                }
            }
        }
        run_start += length;
    }
    if (line_start == layout->pages[*page_index].count) {
        float height = last_style.font_size * 1.25f;
        if (height > line_height) line_height = height;
        if (!paragraph_line_room(layout, page_index, &line_start, cursor_y, line_height)) return 0;
        if (!add_empty_line(layout, *page_index, block_index, left, *cursor_y,
                            run_start, &last_style)) return 0;
        x += 12.0f;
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
            float available_height = bottom - *cursor_y;
            int can_split_here = desired > bottom - top && available_height >= minimum;
            if (desired > available_height && *cursor_y > top && !can_split_here) {
                if (!layout_add_page(layout)) goto done;
                ++*page_index; *cursor_y = top;
                float needed = desired <= bottom - top ? desired : minimum;
                if (row >= table->header_rows && header_height + needed <= bottom - top) {
                    for (size_t header = 0; header < table->header_rows; ++header) {
                        if (!add_table_row(layout, table, block_index, header, *page_index, *cursor_y,
                                           widths, cells, rows[header], 0, rows[header].lines)) goto done;
                        *cursor_y += table_row_height(rows[header], rows[header].lines);
                    }
                }
            }
            if (desired > bottom - *cursor_y) {
                float room = bottom - *cursor_y - 2.0f * CW_CELL_PADDING_Y;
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

CWLayout *cw_document_layout(const CWDocument *document) {
    CWLayout *layout;
    size_t block_index, page_index = 0;
    float cursor_y;
    if (!document) return NULL;
    layout = (CWLayout *)calloc(1, sizeof(*layout));
    if (!layout) return NULL;
    layout->page = document->page;
    layout->measure_text = document->measure_text;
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
