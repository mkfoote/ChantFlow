#ifndef CWORD_CWORD_H
#define CWORD_CWORD_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && defined(CWORD_SHARED)
#  if defined(CWORD_BUILDING)
#    define CWORD_API __declspec(dllexport)
#  else
#    define CWORD_API __declspec(dllimport)
#  endif
#else
#  define CWORD_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CWDocument CWDocument;
typedef struct CWLayout CWLayout;
typedef struct CWTextEdit CWTextEdit;

typedef struct {
    uint8_t r, g, b, a;
} CWColor;

typedef enum {
    CW_ALIGN_LEFT,
    CW_ALIGN_CENTER,
    CW_ALIGN_RIGHT,
    CW_ALIGN_JUSTIFIED
} CWAlignment;

typedef struct {
    const char *font_family;
    float font_size;
    uint8_t bold;
    uint8_t italic;
    uint8_t underline;
    CWColor foreground;
    CWColor background;
    uint8_t strikethrough;
} CWTextStyle;

typedef uint32_t CWStyleFields;
enum {
    CW_STYLE_FONT = 1u << 0,
    CW_STYLE_SIZE = 1u << 1,
    CW_STYLE_BOLD = 1u << 2,
    CW_STYLE_ITALIC = 1u << 3,
    CW_STYLE_UNDERLINE = 1u << 4,
    CW_STYLE_STRIKE = 1u << 5,
    CW_STYLE_FOREGROUND = 1u << 6,
    CW_STYLE_BACKGROUND = 1u << 7
};

/* Measure a UTF-8 span in points. Return a negative value to use the core fallback.
   The span isn't necessarily NUL-terminated. */
typedef float (*CWMeasureText)(const char *utf8, size_t byte_count, const CWTextStyle *style);

typedef struct {
    float width;
    float height;
    float margin_top;
    float margin_right;
    float margin_bottom;
    float margin_left;
} CWPageSetup;

typedef enum {
    CW_ITEM_TEXT,
    CW_ITEM_IMAGE,
    CW_ITEM_TABLE_CELL
} CWLayoutItemType;

typedef struct {
    size_t offset, length;
    float x, width; /* Relative to the start of the cell line. */
    CWTextStyle style;
} CWCellTextRun;

typedef struct {
    size_t offset, length; /* UTF-8 byte range in the cell's document text. */
    float width;
    float x; /* Relative to the cell's left text padding. */
    const CWCellTextRun *runs; /* Borrowed from the snapshot. */
    size_t run_count;
} CWCellLine;

typedef struct {
    CWLayoutItemType type;
    float x, y, width, height;
    const char *text;
    const char *resource;
    CWTextStyle style;
    CWColor fill;
    uint32_t block_index;
    uint32_t row;
    uint32_t column;
    size_t text_offset; /* UTF-8 byte offset of text in the paragraph or cell. */
    const CWCellLine *cell_lines; /* Borrowed from the snapshot. */
    size_t cell_line_count;
    float cell_line_height;
} CWLayoutItem;

#define CW_CELL_PADDING_X 6.0f
#define CW_CELL_PADDING_Y 5.0f

typedef struct {
    CWLayoutItemType type;
    uint32_t block_index;
    uint32_t row;
    uint32_t column;
} CWTextTarget;

CWORD_API CWTextStyle cw_text_style_default(void);
CWORD_API CWPageSetup cw_page_setup_letter(void);
CWORD_API CWPageSetup cw_page_setup_a4(void);

CWORD_API CWDocument *cw_document_create(void);
CWORD_API void cw_document_destroy(CWDocument *document);
CWORD_API void cw_document_set_page_setup(CWDocument *document, CWPageSetup setup);
CWORD_API void cw_document_set_text_measurer(CWDocument *document, CWMeasureText measure_text);
CWORD_API CWPageSetup cw_document_page_setup(const CWDocument *document);
CWORD_API size_t cw_document_block_count(const CWDocument *document);

/* Paragraphs are addressed by their document block index. Text offsets are UTF-8 byte offsets. */
CWORD_API size_t cw_document_append_paragraph(CWDocument *document, CWAlignment alignment,
                                               float space_before, float space_after);
CWORD_API int cw_paragraph_append_text(CWDocument *document, size_t block_index,
                                       const char *utf8, CWTextStyle style);
CWORD_API int cw_paragraph_insert_text(CWDocument *document, size_t block_index,
                                       size_t utf8_offset, const char *utf8, CWTextStyle style);
CWORD_API int cw_paragraph_delete_text(CWDocument *document, size_t block_index,
                                       size_t utf8_offset, size_t byte_count);

CWORD_API size_t cw_document_append_image(CWDocument *document, const char *resource,
                                           float width, float height, CWAlignment alignment);
CWORD_API size_t cw_document_append_table(CWDocument *document, size_t rows, size_t columns,
                                           const float *column_widths);
CWORD_API int cw_table_set_cell(CWDocument *document, size_t block_index, size_t row, size_t column,
                                const char *utf8, CWTextStyle style, CWColor fill);
CWORD_API int cw_table_set_header_rows(CWDocument *document, size_t block_index, size_t header_rows);

/* Layout objects are immutable snapshots and stay valid until destroyed. */
CWORD_API CWLayout *cw_document_layout(const CWDocument *document);
CWORD_API void cw_layout_destroy(CWLayout *layout);
CWORD_API size_t cw_layout_page_count(const CWLayout *layout);
CWORD_API CWPageSetup cw_layout_page_setup(const CWLayout *layout);
CWORD_API size_t cw_layout_item_count(const CWLayout *layout, size_t page_index);
CWORD_API const CWLayoutItem *cw_layout_item(const CWLayout *layout, size_t page_index,
                                              size_t item_index);
CWORD_API int cw_layout_text_target_at(const CWLayout *layout, size_t page_index,
                                       float x, float y, CWTextTarget *target);

/* One staged edit at a time. Keep the document alive and unchanged until the
   edit is committed or destroyed. Destroying an edit discards uncommitted changes. */
CWORD_API CWTextEdit *cw_text_edit_begin(CWDocument *document, CWTextTarget target);
CWORD_API void cw_text_edit_destroy(CWTextEdit *edit);
/* The returned string is borrowed until the next update or destruction. */
CWORD_API const char *cw_text_edit_text(const CWTextEdit *edit);
/* Updates a single changed span between the common UTF-8 prefix and suffix.
   Unchanged runs retain their style and inserted text inherits nearby formatting. */
CWORD_API int cw_text_edit_update(CWTextEdit *edit, const char *utf8);
/* Replace an exact UTF-8 byte range at character boundaries. */
CWORD_API int cw_text_edit_replace(CWTextEdit *edit, size_t offset, size_t length,
                                    const char *utf8);
/* Gets the first style in a UTF-8 range and flags attributes that vary.
   For a zero-length range, uses the preceding character if present.
   The font family is borrowed until the edit is updated or destroyed. */
CWORD_API int cw_text_edit_style(const CWTextEdit *edit, size_t offset, size_t length,
                                  CWTextStyle *style, CWStyleFields *mixed);
/* Changes only the requested fields on each run in a UTF-8 range. */
CWORD_API int cw_text_edit_format(CWTextEdit *edit, size_t offset, size_t length,
                                   CWTextStyle style, CWStyleFields fields);
CWORD_API CWAlignment cw_text_edit_alignment(const CWTextEdit *edit);
CWORD_API int cw_text_edit_set_alignment(CWTextEdit *edit, CWAlignment alignment);
/* Returns an owned layout of the staged edit without changing the document. */
CWORD_API CWLayout *cw_text_edit_preview(CWTextEdit *edit);
/* On success returns an owned snapshot and closes the edit to further changes.
   On failure the document and staged edit remain unchanged. */
CWORD_API CWLayout *cw_text_edit_commit(CWTextEdit *edit);

#ifdef __cplusplus
}
#endif
#endif
