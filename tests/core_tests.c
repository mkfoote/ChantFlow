#include "cword/cword.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_rich_document_layout(void) {
    CWDocument *document = cw_document_create();
    CWTextStyle body = cw_text_style_default();
    CWTextStyle heading = body;
    CWTextStyle accent = body;
    CWLayout *layout;
    size_t paragraph, table, page, item;
    int saw_text = 0, saw_image = 0, saw_cell = 0;
    float columns[] = {1.0f, 2.0f, 1.0f};

    assert(document);
    heading.font_family = "serif";
    heading.font_size = 24.0f;
    heading.bold = 1;
    heading.foreground = (CWColor){35, 65, 115, 255};
    accent.bold = 1;
    accent.foreground = (CWColor){180, 45, 75, 255};

    paragraph = cw_document_append_paragraph(document, CW_ALIGN_CENTER, 0.0f, 16.0f);
    assert(paragraph != SIZE_MAX);
    assert(cw_paragraph_append_text(document, paragraph, "CWord Processor", heading));

    paragraph = cw_document_append_paragraph(document, CW_ALIGN_LEFT, 0.0f, 12.0f);
    assert(cw_paragraph_append_text(document, paragraph,
           "A portable C engine lays out this paragraph and preserves ", body));
    assert(cw_paragraph_append_text(document, paragraph, "rich styles", accent));
    assert(cw_paragraph_append_text(document, paragraph, " across line and page boundaries.", body));

    assert(cw_document_append_image(document, "sample-image.png", 300.0f, 160.0f,
                                    CW_ALIGN_CENTER) != SIZE_MAX);

    table = cw_document_append_table(document, 3, 3, columns);
    assert(table != SIZE_MAX);
    assert(cw_table_set_header_rows(document, table, 1));
    assert(cw_table_set_cell(document, table, 0, 0, "Feature", accent,
                             (CWColor){225, 232, 245, 255}));
    assert(cw_table_set_cell(document, table, 0, 1, "Implementation", accent,
                             (CWColor){225, 232, 245, 255}));
    assert(cw_table_set_cell(document, table, 0, 2, "Status", accent,
                             (CWColor){225, 232, 245, 255}));
    assert(cw_table_set_cell(document, table, 1, 0, "Pagination", body,
                             (CWColor){255, 255, 255, 255}));
    assert(cw_table_set_cell(document, table, 1, 1, "Core layout snapshots", body,
                             (CWColor){255, 255, 255, 255}));
    assert(cw_table_set_cell(document, table, 1, 2, "Ready", body,
                             (CWColor){235, 248, 238, 255}));

    layout = cw_document_layout(document);
    assert(layout);
    assert(cw_layout_page_count(layout) >= 1);
    for (page = 0; page < cw_layout_page_count(layout); ++page) {
        CWPageSetup setup = cw_layout_page_setup(layout);
        for (item = 0; item < cw_layout_item_count(layout, page); ++item) {
            const CWLayoutItem *value = cw_layout_item(layout, page, item);
            assert(value);
            assert(value->x >= 0.0f && value->y >= 0.0f);
            assert(value->x + value->width <= setup.width + 0.1f);
            assert(value->y <= setup.height + 0.1f);
            if (value->type == CW_ITEM_TEXT) saw_text = 1;
            if (value->type == CW_ITEM_IMAGE) saw_image = 1;
            if (value->type == CW_ITEM_TABLE_CELL) saw_cell = 1;
        }
    }
    assert(saw_text && saw_image && saw_cell);
    cw_layout_destroy(layout);
    cw_document_destroy(document);
}

static void test_editing_and_pagination(void) {
    CWDocument *document = cw_document_create();
    CWTextStyle style = cw_text_style_default();
    CWPageSetup small = {240.0f, 160.0f, 15.0f, 15.0f, 15.0f, 15.0f};
    CWLayout *layout;
    size_t paragraph, index;
    const char *sentence = "Pagination is deterministic and owned by the shared engine. ";

    cw_document_set_page_setup(document, small);
    paragraph = cw_document_append_paragraph(document, CW_ALIGN_LEFT, 0.0f, 6.0f);
    assert(cw_paragraph_append_text(document, paragraph, "Hello world", style));
    assert(cw_paragraph_insert_text(document, paragraph, 5, ", portable", style));
    assert(cw_paragraph_delete_text(document, paragraph, 0, 6));
    for (index = 0; index < 30; ++index)
        assert(cw_paragraph_append_text(document, paragraph, sentence, style));

    layout = cw_document_layout(document);
    assert(layout);
    assert(cw_layout_page_count(layout) > 2);
    cw_layout_destroy(layout);
    cw_document_destroy(document);
}

int main(void) {
    test_rich_document_layout();
    test_editing_and_pagination();
    puts("cword_core_tests: all tests passed");
    return 0;
}
