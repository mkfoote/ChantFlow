#include "cword/cword.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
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
    assert(cw_paragraph_append_text(document, paragraph, "ChantFlow", heading));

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

static void test_page_text_edit_round_trip(void) {
    CWDocument *document = cw_document_create();
    CWTextStyle normal = cw_text_style_default();
    CWTextStyle emphasis = normal;
    emphasis.bold = 1;
    emphasis.foreground = (CWColor){140, 30, 60, 255};
    CWPageSetup setup = {190.0f, 115.0f, 10, 10, 10, 10};
    cw_document_set_page_setup(document, setup);
    size_t paragraph = cw_document_append_paragraph(document, CW_ALIGN_LEFT, 0, 0);
    assert(cw_paragraph_append_text(document, paragraph, "Cafe", normal));
    assert(cw_paragraph_append_text(document, paragraph, " RÉSUMÉ ", emphasis));
    assert(cw_paragraph_append_text(document, paragraph, "🦊", normal));
    size_t table = cw_document_append_table(document, 12, 2, NULL);
    CWColor header_fill = {220, 230, 245, 255};
    assert(cw_table_set_header_rows(document, table, 1));
    assert(cw_table_set_cell(document, table, 0, 0, "Header", emphasis, header_fill));

    CWLayout *before = cw_document_layout(document);
    assert(before);
    const CWLayoutItem *first = cw_layout_item(before, 0, 0);
    assert(first && strcmp(first->text, "Cafe") == 0);
    CWTextTarget target;
    assert(!cw_layout_text_target_at(before, 0, 0, 0, &target));
    assert(cw_layout_text_target_at(before, 0, first->x + 1, first->y + 1, &target));
    assert(target.type == CW_ITEM_TEXT && target.block_index == paragraph);
    CWTextEdit *edit = cw_text_edit_begin(document, target);
    assert(edit && strcmp(cw_text_edit_text(edit), "Cafe RÉSUMÉ 🦊") == 0);
    assert(cw_text_edit_update(edit, "Café RÉSUMÉ 🦊"));
    cw_text_edit_destroy(edit);
    edit = cw_text_edit_begin(document, target);
    assert(edit && strcmp(cw_text_edit_text(edit), "Cafe RÉSUMÉ 🦊") == 0);
    assert(cw_text_edit_update(edit, "Café RÉSUMÉ 🦊"));
    assert(cw_text_edit_update(edit, "Café RÉSUMÉ 🦋\nOne\nTwo\nThree\nFour\nFive\nSix\nSeven"));
    CWLayout *after = cw_text_edit_commit(edit);
    assert(after && cw_layout_page_count(after) > cw_layout_page_count(before));
    assert(!cw_text_edit_commit(edit));
    assert(strcmp(first->text, "Cafe") == 0);
    cw_text_edit_destroy(edit);

    int found_emphasis = 0;
    int found_butterfly = 0;
    int found_last_line = 0;
    for (size_t page = 0; page < cw_layout_page_count(after); ++page) {
        for (size_t index = 0; index < cw_layout_item_count(after, page); ++index) {
            const CWLayoutItem *item = cw_layout_item(after, page, index);
            if (item->type != CW_ITEM_TEXT) continue;
            if (strcmp(item->text, "RÉSUMÉ") == 0) {
                assert(item->style.bold && item->style.foreground.r == 140);
                found_emphasis = 1;
            }
            if (strcmp(item->text, "🦋") == 0) {
                assert(!item->style.bold);
                found_butterfly = 1;
            }
            if (strcmp(item->text, "Seven") == 0) {
                assert(page > 0);
                assert(cw_layout_text_target_at(after, page, item->x + 1, item->y + 1, &target));
                assert(target.block_index == paragraph);
                found_last_line = 1;
            }
        }
    }
    assert(found_emphasis && found_butterfly && found_last_line);

    edit = cw_text_edit_begin(document, target);
    assert(edit && cw_text_edit_update(edit, ""));
    CWLayout *cleared = cw_text_edit_commit(edit);
    assert(cleared);
    cw_text_edit_destroy(edit);
    first = cw_layout_item(cleared, 0, 0);
    assert(first && !*first->text && first->width > 0);
    assert(cw_layout_text_target_at(cleared, 0, first->x + 1, first->y + 1, &target));
    assert(target.type == CW_ITEM_TEXT && target.block_index == paragraph);

    const CWLayoutItem *repeated = cw_layout_item(cleared, 1, 0);
    assert(repeated && repeated->type == CW_ITEM_TABLE_CELL && repeated->row == 0);
    assert(cw_layout_text_target_at(cleared, 1, repeated->x + 1, repeated->y + 1, &target));
    assert(target.type == CW_ITEM_TABLE_CELL && target.block_index == table && target.row == 0);
    edit = cw_text_edit_begin(document, target);
    assert(edit && strcmp(cw_text_edit_text(edit), "Header") == 0);
    assert(cw_text_edit_update(edit, "Updated\nHeader"));
    CWLayout *updated = cw_text_edit_commit(edit);
    assert(updated);
    cw_text_edit_destroy(edit);
    size_t copies = 0;
    for (size_t page = 0; page < cw_layout_page_count(updated); ++page) {
        for (size_t index = 0; index < cw_layout_item_count(updated, page); ++index) {
            const CWLayoutItem *item = cw_layout_item(updated, page, index);
            if (item->type != CW_ITEM_TABLE_CELL || item->row != 0 || item->column != 0) continue;
            assert(strcmp(item->text, "Updated\nHeader") == 0);
            assert(item->style.bold && item->fill.b == header_fill.b && item->height > repeated->height);
            ++copies;
        }
    }
    assert(copies > 1);
    cw_layout_destroy(updated);
    cw_layout_destroy(cleared);
    cw_layout_destroy(after);
    cw_layout_destroy(before);
    cw_document_destroy(document);
}

static float measure_wide_text(const char *text, size_t length, const CWTextStyle *style) {
    (void)style;
    return length > 0 && text[0] == 'M' ? (float)length * 25.0f : -1.0f;
}

static void test_measured_text_reflows_on_apply(void) {
    CWDocument *document = cw_document_create();
    CWPageSetup setup = {120, 80, 10, 10, 10, 10};
    cw_document_set_page_setup(document, setup);
    cw_document_set_text_measurer(document, measure_wide_text);
    size_t paragraph = cw_document_append_paragraph(document, CW_ALIGN_LEFT, 0, 0);
    assert(cw_paragraph_append_text(document, paragraph, "MMM", cw_text_style_default()));
    CWTextTarget target = {CW_ITEM_TEXT, (uint32_t)paragraph, 0, 0};
    CWTextEdit *edit = cw_text_edit_begin(document, target);
    assert(edit && cw_text_edit_update(edit, "MMM MMM"));
    CWLayout *layout = cw_text_edit_commit(edit);
    assert(layout);
    const CWLayoutItem *first = cw_layout_item(layout, 0, 0);
    const CWLayoutItem *second = cw_layout_item(layout, 0, 2);
    assert(first && second && first->width == 75.0f && second->width == 75.0f);
    assert(first->x == second->x && first->y < second->y);
    assert(cw_layout_text_target_at(layout, 0, second->x + 74, second->y + 1, &target));
    assert(target.block_index == paragraph);
    cw_layout_destroy(layout);
    cw_text_edit_destroy(edit);
    cw_document_destroy(document);
}

static void test_inline_edit_offsets_and_preview(void) {
    CWDocument *document = cw_document_create();
    size_t block = cw_document_append_paragraph(document, CW_ALIGN_LEFT, 0, 0);
    CWTextStyle style = cw_text_style_default();
    assert(cw_paragraph_append_text(document, block, " é", style));
    style.bold = 1;
    assert(cw_paragraph_append_text(document, block, "é\n", style));
    CWTextTarget target = {CW_ITEM_TEXT, (uint32_t)block, 0, 0};
    CWTextEdit *edit = cw_text_edit_begin(document, target);
    assert(edit && !cw_text_edit_replace(edit, 2, 1, ""));
    assert(cw_text_edit_replace(edit, 3, 2, "🦊"));
    CWLayout *preview = cw_text_edit_preview(edit);
    assert(preview && strcmp(cw_text_edit_text(edit), " é🦊\n") == 0);
    const CWLayoutItem *leading = cw_layout_item(preview, 0, 0);
    const CWLayoutItem *first = cw_layout_item(preview, 0, 1);
    const CWLayoutItem *second = cw_layout_item(preview, 0, 2);
    const CWLayoutItem *blank = cw_layout_item(preview, 0, 3);
    assert(leading && first && second && blank);
    assert(leading->text_offset == 0 && strcmp(leading->text, " ") == 0 && leading->width > 0);
    assert(first->text_offset == 1 && strcmp(first->text, "é") == 0 && !first->style.bold);
    assert(second->text_offset == 3 && strcmp(second->text, "🦊") == 0 && second->style.bold);
    assert(blank->text_offset == 8 && !*blank->text && blank->y > second->y);
    cw_layout_destroy(preview);
    cw_text_edit_destroy(edit);
    edit = cw_text_edit_begin(document, target);
    assert(edit && strcmp(cw_text_edit_text(edit), " éé\n") == 0);
    cw_text_edit_destroy(edit);
    cw_document_destroy(document);
}

static void test_inline_cell_wrap_and_continuation(void) {
    CWDocument *document = cw_document_create();
    CWPageSetup setup = {160, 100, 10, 10, 10, 10};
    cw_document_set_page_setup(document, setup);
    size_t table = cw_document_append_table(document, 2, 2, NULL);
    CWTextStyle style = cw_text_style_default();
    style.bold = 1;
    CWColor fill = {220, 235, 250, 255};
    assert(cw_table_set_cell(document, table, 0, 0, "Header", style, fill));
    assert(cw_table_set_header_rows(document, table, 1));
    assert(cw_table_set_cell(document, table, 1, 0, "Café", style, fill));
    assert(cw_table_set_cell(document, table, 1, 1, "Other", style, fill));

    CWTextTarget target = {CW_ITEM_TABLE_CELL, (uint32_t)table, 1, 0};
    CWTextEdit *edit = cw_text_edit_begin(document, target);
    const char *inserted = " 🦋 across cells\nSecond\nThird\nFourth\nFifth\n";
    const char *expected = "Café 🦋 across cells\nSecond\nThird\nFourth\nFifth\n";
    assert(edit && cw_text_edit_replace(edit, strlen("Café"), 0, inserted));
    CWLayout *layout = cw_text_edit_commit(edit);
    assert(layout && cw_layout_page_count(layout) > 1);
    cw_text_edit_destroy(edit);

    size_t last_end = 0, fragments = 0, headers = 0;
    int started_on_first_page = 0;
    for (size_t page = 0; page < cw_layout_page_count(layout); ++page) {
        for (size_t index = 0; index < cw_layout_item_count(layout, page); ++index) {
            const CWLayoutItem *item = cw_layout_item(layout, page, index);
            assert(item->y + item->height <= setup.height - setup.margin_bottom);
            if (item->row == 0 && item->column == 0) ++headers;
            if (item->row != 1 || item->column != 0) continue;
            if (page == 0) started_on_first_page = 1;
            ++fragments;
            assert(item->cell_line_count > 0 && item->style.bold && item->fill.b == fill.b);
            CWTextTarget hit;
            assert(cw_layout_text_target_at(layout, page, item->x + 1, item->y + 1, &hit));
            assert(hit.type == target.type && hit.block_index == target.block_index &&
                   hit.row == target.row && hit.column == target.column);
            for (size_t line = 0; line < item->cell_line_count; ++line) {
                CWCellLine span = item->cell_lines[line];
                assert(span.width <= item->width - 2.0f * CW_CELL_PADDING_X);
                assert(span.offset == last_end ||
                      (expected[last_end] == '\n' && span.offset == last_end + 1));
                assert(memcmp(item->text + (span.offset - item->text_offset),
                              expected + span.offset, span.length) == 0);
                last_end = span.offset + span.length;
            }
        }
    }
    assert(started_on_first_page && fragments > 1 && headers > 1 && last_end == strlen(expected));
    edit = cw_text_edit_begin(document, target);
    assert(edit && strcmp(cw_text_edit_text(edit), expected) == 0);
    cw_text_edit_destroy(edit);
    cw_layout_destroy(layout);
    cw_document_destroy(document);
}

static void test_range_formatting_preserves_runs(void) {
    CWDocument *document = cw_document_create();
    CWPageSetup page = {240, 100, 10, 10, 10, 10};
    cw_document_set_page_setup(document, page);
    size_t paragraph = cw_document_append_paragraph(document, CW_ALIGN_LEFT, 55, 0);
    CWTextStyle style = cw_text_style_default();
    assert(cw_paragraph_append_text(document, paragraph, "aé", style));
    style.bold = 1;
    assert(cw_paragraph_append_text(document, paragraph, "bc", style));
    CWTextTarget target = {CW_ITEM_TEXT, (uint32_t)paragraph, 0, 0};
    CWTextEdit *edit = cw_text_edit_begin(document, target);
    CWTextStyle summary;
    CWStyleFields mixed;
    assert(edit && cw_text_edit_style(edit, 1, 3, &summary, &mixed));
    assert(!summary.bold && mixed == CW_STYLE_BOLD);
    style.font_size = 30;
    style.italic = 1;
    style.foreground = (CWColor){145, 27, 64, 255};
    CWStyleFields fields = CW_STYLE_SIZE | CW_STYLE_ITALIC | CW_STYLE_FOREGROUND;
    assert(!cw_text_edit_format(edit, 2, 2, style, fields));
    assert(cw_text_edit_format(edit, 1, 3, style, fields));
    assert(cw_text_edit_style(edit, 1, 3, &summary, &mixed));
    assert(summary.italic && summary.font_size == 30 && mixed == CW_STYLE_BOLD);
    assert(cw_text_edit_set_alignment(edit, CW_ALIGN_CENTER));
    CWLayout *layout = cw_text_edit_commit(edit);
    assert(layout && cw_layout_page_count(layout) == 2);
    const CWLayoutItem *left = cw_layout_item(layout, 1, 0);
    const CWLayoutItem *accent = cw_layout_item(layout, 1, 1);
    const CWLayoutItem *bold = cw_layout_item(layout, 1, 2);
    const CWLayoutItem *right = cw_layout_item(layout, 1, 3);
    assert(left && accent && bold && right);
    assert(left->x > page.margin_left && left->y == accent->y && bold->y == right->y);
    assert(!left->style.italic && !right->style.italic);
    assert(!accent->style.bold && bold->style.bold && bold->style.foreground.r == 145);
    cw_layout_destroy(layout);
    cw_text_edit_destroy(edit);
    cw_document_destroy(document);
}

static void test_cell_formatting_and_typing_style(void) {
    CWDocument *document = cw_document_create();
    size_t table = cw_document_append_table(document, 1, 1, NULL);
    CWColor fill = {238, 240, 245, 255};
    CWTextStyle style = cw_text_style_default();
    assert(cw_table_set_cell(document, table, 0, 0, "left right", style, fill));
    CWTextTarget target = {CW_ITEM_TABLE_CELL, (uint32_t)table, 0, 0};
    CWTextEdit *edit = cw_text_edit_begin(document, target);
    style.strikethrough = 1;
    style.background = (CWColor){255, 220, 0, 255};
    assert(edit && cw_text_edit_format(edit, 5, 5, style, CW_STYLE_STRIKE | CW_STYLE_BACKGROUND));
    assert(cw_text_edit_replace(edit, 10, 0, "!"));
    assert(cw_text_edit_set_alignment(edit, CW_ALIGN_RIGHT));
    CWLayout *layout = cw_text_edit_commit(edit);
    assert(layout);
    const CWLayoutItem *cell = cw_layout_item(layout, 0, 0);
    assert(cell && cell->type == CW_ITEM_TABLE_CELL && cell->cell_line_count == 1 && cell->fill.b == fill.b);
    const CWCellLine *line = cell->cell_lines;
    assert(line->x > 0 && line->run_count == 2);
    assert(line->runs[0].length == 5 && !line->runs[0].style.strikethrough);
    assert(line->runs[1].offset == 5 && line->runs[1].length == 6);
    assert(line->runs[1].style.strikethrough && line->runs[1].style.background.g == 220);
    assert(strcmp(cell->text, "left right!") == 0);
    cw_layout_destroy(layout);
    cw_text_edit_destroy(edit);
    cw_document_destroy(document);
}

static const CWLayoutItem *find_item(const CWLayout *layout, size_t block, size_t *found_page) {
    for (size_t page = 0; page < cw_layout_page_count(layout); ++page) {
        for (size_t index = 0; index < cw_layout_item_count(layout, page); ++index) {
            const CWLayoutItem *item = cw_layout_item(layout, page, index);
            if (item->block_index != block) continue;
            if (found_page) *found_page = page;
            return item;
        }
    }
    return NULL;
}

static void test_image_flow_and_transforms(void) {
    CWDocument *document = cw_document_create();
    cw_document_set_page_setup(document, (CWPageSetup){360, 200, 20, 20, 20, 20});
    size_t paragraph = cw_document_append_paragraph(document, CW_ALIGN_LEFT, 0, 0);
    CWTextStyle style = cw_text_style_default();
    assert(cw_paragraph_append_text(document, paragraph,
        "One two three four five six seven eight nine ten eleven twelve thirteen fourteen "
        "fifteen sixteen seventeen eighteen nineteen twenty.", style));
    size_t table = cw_document_append_table(document, 1, 1, NULL);
    CWImageOptions options = cw_image_options_default(50, 80);
    options.x = 150; options.y = 45; options.rotation = 90; options.spacing = 5;
    options.placement = CW_IMAGE_ON_PAGE;
    options.wrap = CW_IMAGE_AROUND;
    options.crop_x = 0.2f; options.crop_width = 0.8f;
    options.opacity = 0.5f;
    size_t image = cw_document_add_image(document, "picture", "An accessible caption", options);
    assert(image != SIZE_MAX);
    CWLayout *around = cw_document_layout(document);
    const CWLayoutItem *picture = find_item(around, image, NULL);
    assert(picture && picture->image_bounds.width > picture->image_bounds.height);
    assert(picture->image.crop_x == 0.2f && picture->image.opacity == 0.5f);
    assert(strcmp(picture->image_description, "An accessible caption") == 0);
    assert(strcmp(picture->image_metadata, "") == 0);
    assert(cw_document_set_image_metadata(document, image,
        "{\"type\":\"gabc\",\"source\":\"(c4) A(f)men.(f.)\"}"));
    CWRect box = picture->image_bounds;
    int left = 0, right = 0;
    for (size_t index = 0; index < cw_layout_item_count(around, 0); ++index) {
        const CWLayoutItem *item = cw_layout_item(around, 0, index);
        if (item->type != CW_ITEM_TEXT || item->width < 1 ||
            item->y + item->height <= box.y - options.spacing ||
            item->y >= box.y + box.height + options.spacing) continue;
        if (item->x + item->width <= box.x - options.spacing + 0.001f) left = 1;
        else if (item->x >= box.x + box.width + options.spacing - 0.001f) right = 1;
        else assert(!"text overlaps the wrapped image");
    }
    assert(left && right);
    size_t table_page;
    const CWLayoutItem *cell = find_item(around, table, &table_page);
    assert(cell && (table_page > 0 || cell->y >= box.y + box.height + options.spacing));

    options.wrap = CW_IMAGE_ABOVE_BELOW;
    assert(cw_document_set_image_options(document, image, options));
    CWLayout *stacked = cw_document_layout(document);
    assert(strcmp(find_item(stacked, image, NULL)->image_metadata,
        "{\"type\":\"gabc\",\"source\":\"(c4) A(f)men.(f.)\"}") == 0);
    for (size_t index = 0; index < cw_layout_item_count(stacked, 0); ++index) {
        const CWLayoutItem *item = cw_layout_item(stacked, 0, index);
        if (item->type != CW_ITEM_TEXT) continue;
        assert(item->y + item->height <= box.y - options.spacing + 0.001f ||
               item->y >= box.y + box.height + options.spacing - 0.001f);
    }
    options.wrap = CW_IMAGE_BEHIND;
    assert(cw_document_set_image_options(document, image, options));
    assert(cw_document_replace_image(document, image, "replacement"));
    CWLayout *behind = cw_document_layout(document);
    assert(strcmp(find_item(behind, image, NULL)->resource, "replacement") == 0);
    assert(strstr(find_item(behind, image, NULL)->image_metadata, "\"type\":\"gabc\"") != NULL);
    assert(strcmp(picture->resource, "picture") == 0);
    assert(cw_document_remove_image(document, image));
    CWLayout *removed = cw_document_layout(document);
    assert(!find_item(removed, image, NULL));
    assert(find_item(removed, paragraph, NULL) && find_item(removed, table, NULL));
    cw_layout_destroy(removed);
    cw_layout_destroy(behind);
    cw_layout_destroy(stacked);
    cw_layout_destroy(around);
    cw_document_destroy(document);
}

static void test_fixed_and_text_anchored_images(void) {
    CWDocument *document = cw_document_create();
    cw_document_set_page_setup(document, (CWPageSetup){300, 140, 10, 10, 10, 10});
    CWTextStyle style = cw_text_style_default();
    size_t preceding = cw_document_append_paragraph(document, CW_ALIGN_LEFT, 0, 0);
    assert(cw_paragraph_append_text(document, preceding, "Earlier text", style));
    size_t anchor = cw_document_append_paragraph(document, CW_ALIGN_LEFT, 0, 0);
    assert(cw_paragraph_append_text(document, anchor, "Image anchor paragraph", style));
    CWImageOptions options = cw_image_options_default(55, 40);
    options.x = 180; options.y = 0;
    options.placement = CW_IMAGE_WITH_TEXT; options.wrap = CW_IMAGE_AROUND; options.anchor = anchor;
    size_t linked = cw_document_add_image(document, "linked", "", options);
    options.placement = CW_IMAGE_ON_PAGE; options.wrap = CW_IMAGE_IN_FRONT; options.page = 0;
    size_t fixed = cw_document_add_image(document, "fixed", "", options);
    CWLayout *before = cw_document_layout(document);
    size_t image_page;
    assert(find_item(before, linked, &image_page) && image_page == 0);
    CWTextEdit *edit = cw_text_edit_begin(document, (CWTextTarget){CW_ITEM_TEXT, (uint32_t)preceding, 0, 0});
    assert(edit && cw_text_edit_update(edit, "1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12"));
    CWLayout *after = cw_text_edit_commit(edit);
    size_t text_page;
    assert(find_item(after, anchor, &text_page) && text_page > 0);
    assert(find_item(after, linked, &image_page) && image_page == text_page);
    assert(find_item(after, fixed, &image_page) && image_page == 0);
    cw_text_edit_destroy(edit);
    cw_layout_destroy(after);
    cw_layout_destroy(before);
    cw_document_destroy(document);
}

static void test_inline_images_follow_exact_text_edits(void) {
    CWDocument *document = cw_document_create();
    size_t paragraph = cw_document_append_paragraph(document, CW_ALIGN_LEFT, 0, 0);
    CWTextStyle style = cw_text_style_default();
    assert(cw_paragraph_append_text(document, paragraph, "éabc", style));
    CWImageOptions options = cw_image_options_default(60, 40);
    options.placement = CW_IMAGE_INLINE;
    options.anchor = paragraph;
    options.anchor_offset = 1;
    assert(cw_document_add_image(document, "invalid", "", options) == SIZE_MAX);
    options.anchor_offset = 3;
    size_t image = cw_document_add_image(document, "inline", "Inline image", options);
    assert(image != SIZE_MAX);
    CWLayout *before = cw_document_layout(document);
    const CWLayoutItem *old_image = find_item(before, image, NULL);
    assert(old_image && old_image->image.anchor_offset == 3);
    assert(cw_layout_item(before, 0, 0)->x < old_image->x);
    assert(cw_layout_item(before, 0, 3)->x >= old_image->x + old_image->width - 0.001f);

    CWTextEdit *edit = cw_text_edit_begin(document, (CWTextTarget){CW_ITEM_TEXT, (uint32_t)paragraph, 0, 0});
    assert(edit && cw_text_edit_replace(edit, 0, 0, "🦋 "));
    CWLayout *preview = cw_text_edit_preview(edit);
    assert(find_item(preview, image, NULL)->image.anchor_offset == 8);
    assert(cw_document_image_options(document, image, &options) && options.anchor_offset == 3);
    CWLayout *committed = cw_text_edit_commit(edit);
    assert(find_item(committed, image, NULL)->image.anchor_offset == 8);
    assert(cw_document_image_options(document, image, &options) && options.anchor_offset == 8);
    cw_layout_destroy(committed);
    cw_layout_destroy(preview);
    cw_text_edit_destroy(edit);
    cw_layout_destroy(before);
    cw_document_destroy(document);
}

static void test_document_serialization_round_trip(void) {
    static const unsigned char png_stub[] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    CWDocument *document = cw_document_create();
    CWPageSetup setup = {595.28f, 841.89f, 42, 43, 44, 45};
    CWTextStyle normal = cw_text_style_default();
    CWTextStyle emphasis = normal;
    void *bytes = NULL;
    size_t byte_count = 0;
    emphasis.font_family = "serif";
    emphasis.font_size = 19;
    emphasis.bold = 1;
    emphasis.background = (CWColor){250, 240, 120, 255};
    cw_document_set_page_setup(document, setup);
    size_t paragraph = cw_document_append_paragraph(document, CW_ALIGN_RIGHT, 3, 9);
    assert(cw_paragraph_append_text(document, paragraph, "Portable ", normal));
    assert(cw_paragraph_append_text(document, paragraph, "document", emphasis));
    CWImageOptions options = cw_image_options_default(123, 87);
    options.placement = CW_IMAGE_ON_PAGE;
    options.wrap = CW_IMAGE_IN_FRONT;
    options.page = 2;
    options.x = 17;
    options.y = 29;
    size_t image = cw_document_add_image(document, "embedded-image", "An image", options);
    assert(image != SIZE_MAX);
    assert(cw_document_set_image_metadata(document, image, "{\"source\":\"test\"}"));
    assert(cw_document_set_image_data(document, image, png_stub, sizeof(png_stub)));
    float widths[] = {1, 3};
    size_t table = cw_document_append_table(document, 2, 2, widths);
    assert(table != SIZE_MAX && cw_table_set_header_rows(document, table, 1));
    assert(cw_table_set_cell(document, table, 0, 0, "Heading", emphasis,
                             (CWColor){220, 230, 240, 255}));

    assert(cw_document_serialize(document, &bytes, &byte_count));
    assert(bytes && byte_count > 64);
    CWDocument *loaded = cw_document_deserialize(bytes, byte_count);
    assert(loaded);
    assert(cw_document_block_count(loaded) == cw_document_block_count(document));
    CWPageSetup loaded_setup = cw_document_page_setup(loaded);
    assert(loaded_setup.width == setup.width && loaded_setup.margin_left == setup.margin_left);
    CWLayout *layout = cw_document_layout(loaded);
    assert(layout);
    const CWLayoutItem *loaded_image = find_item(layout, image, NULL);
    assert(loaded_image && strcmp(loaded_image->resource, "embedded-image") == 0);
    assert(strcmp(loaded_image->image_description, "An image") == 0);
    assert(strcmp(loaded_image->image_metadata, "{\"source\":\"test\"}") == 0);
    assert(loaded_image->image_data_size == sizeof(png_stub));
    assert(memcmp(loaded_image->image_data, png_stub, sizeof(png_stub)) == 0);
    assert(!cw_document_deserialize(bytes, byte_count - 1));
    ((unsigned char *)bytes)[0] = 'X';
    assert(!cw_document_deserialize(bytes, byte_count));

    cw_layout_destroy(layout);
    cw_document_destroy(loaded);
    cw_document_serialized_data_destroy(bytes);
    cw_document_destroy(document);
}

int main(void) {
    test_rich_document_layout();
    test_editing_and_pagination();
    test_page_text_edit_round_trip();
    test_measured_text_reflows_on_apply();
    test_inline_edit_offsets_and_preview();
    test_inline_cell_wrap_and_continuation();
    test_range_formatting_preserves_runs();
    test_cell_formatting_and_typing_style();
    test_image_flow_and_transforms();
    test_fixed_and_text_anchored_images();
    test_inline_images_follow_exact_text_edits();
    test_document_serialization_round_trip();
    puts("cword_core_tests: all tests passed");
    return 0;
}
