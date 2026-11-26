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
} CWTextStyle;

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
    CWLayoutItemType type;
    float x, y, width, height;
    const char *text;
    const char *resource;
    CWTextStyle style;
    CWColor fill;
    uint32_t block_index;
    uint32_t row;
    uint32_t column;
} CWLayoutItem;

CWORD_API CWTextStyle cw_text_style_default(void);
CWORD_API CWPageSetup cw_page_setup_letter(void);
CWORD_API CWPageSetup cw_page_setup_a4(void);

CWORD_API CWDocument *cw_document_create(void);
CWORD_API void cw_document_destroy(CWDocument *document);
CWORD_API void cw_document_set_page_setup(CWDocument *document, CWPageSetup setup);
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

#ifdef __cplusplus
}
#endif
#endif
