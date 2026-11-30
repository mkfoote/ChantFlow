#include <QApplication>
#include <QAction>
#include <QCloseEvent>
#include <QColorDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QImage>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSaveFile>
#include <QStatusBar>
#include <QTextDocument>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <climits>
#include <functional>
#include <memory>
#include <utility>

#include "cword/cword.h"

namespace {

QColor qcolor(CWColor value) {
    return QColor(value.r, value.g, value.b, value.a);
}

class DocumentEngine {
public:
    DocumentEngine() : document_(cw_document_create()) { buildWelcomeDocument(); relayout(); }
    ~DocumentEngine() {
        cw_layout_destroy(layout_);
        cw_document_destroy(document_);
    }

    DocumentEngine(const DocumentEngine &) = delete;
    DocumentEngine &operator=(const DocumentEngine &) = delete;

    const CWLayout *layout() const { return layout_; }

    void reset() {
        cw_layout_destroy(layout_);
        cw_document_destroy(document_);
        layout_ = nullptr;
        document_ = cw_document_create();
        buildWelcomeDocument();
        relayout();
    }

    bool load(const QByteArray &data) {
        CWDocument *loaded = cw_document_deserialize(data.constData(), static_cast<size_t>(data.size()));
        if (!loaded) return false;
        CWLayout *updated = cw_document_layout(loaded);
        if (!updated) { cw_document_destroy(loaded); return false; }
        cw_layout_destroy(layout_);
        cw_document_destroy(document_);
        document_ = loaded;
        layout_ = updated;
        return true;
    }

    bool save(QByteArray &result) const {
        void *data = nullptr;
        size_t size = 0;
        if (!cw_document_serialize(document_, &data, &size) || size > INT_MAX) {
            cw_document_serialized_data_destroy(data);
            return false;
        }
        result = QByteArray(static_cast<const char *>(data), static_cast<int>(size));
        cw_document_serialized_data_destroy(data);
        return true;
    }

    CWTextEdit *beginEdit(CWTextTarget target) {
        return cw_text_edit_begin(document_, target);
    }

    bool apply(CWTextEdit *edit) {
        CWLayout *updated = cw_text_edit_commit(edit);
        if (!updated) return false;
        installLayout(updated);
        return true;
    }

    void appendText(const QString &value, bool bold, const QColor &color) {
        if (value.trimmed().isEmpty()) return;
        CWTextStyle style = cw_text_style_default();
        style.font_size = 13.0f;
        style.bold = bold;
        style.foreground = {static_cast<uint8_t>(color.red()), static_cast<uint8_t>(color.green()),
                            static_cast<uint8_t>(color.blue()), 255};
        const auto block = cw_document_append_paragraph(document_, CW_ALIGN_LEFT, 4.0f, 12.0f);
        const QByteArray utf8 = value.toUtf8();
        cw_paragraph_append_text(document_, block, utf8.constData(), style);
        relayout();
    }

    void appendImage(const QString &path = QStringLiteral("image-placeholder")) {
        const QByteArray utf8 = path.toUtf8();
        const size_t block = cw_document_append_image(document_, utf8.constData(), 320.0f, 150.0f,
                                                       CW_ALIGN_CENTER);
        QFile file(path);
        if (block != SIZE_MAX && file.open(QIODevice::ReadOnly)) {
            const QByteArray data = file.readAll();
            if (!data.isEmpty()) cw_document_set_image_data(document_, block, data.constData(),
                                                             static_cast<size_t>(data.size()));
        }
        relayout();
    }

    void appendTable(bool welcome = false) {
        const std::array<float, 3> widths{1.0f, 2.0f, 1.0f};
        const auto table = cw_document_append_table(document_, 4, widths.size(), widths.data());
        if (table == SIZE_MAX) return;
        cw_table_set_header_rows(document_, table, 1);
        CWTextStyle header = cw_text_style_default();
        header.bold = 1;
        header.foreground = {30, 55, 95, 255};
        const CWTextStyle body = cw_text_style_default();
        const CWColor headerFill{226, 234, 248, 255};
        const CWColor bodyFill{255, 255, 255, 255};
        const char *values[4][3] = {
            {"Feature", "Shared engine implementation", "Status"},
            {"Text", "Rich UTF-8 style runs", "Ready"},
            {"Pages", "Automatic line and page breaks", "Ready"},
            {"Tables", "Weighted columns and repeated headers", "Ready"},
        };
        for (size_t row = 0; row < 4; ++row)
            for (size_t column = 0; column < 3; ++column)
                cw_table_set_cell(document_, table, row, column, welcome ? values[row][column] : "",
                                  row == 0 ? header : body, row == 0 ? headerFill : bodyFill);
        relayout();
    }

private:
    void buildWelcomeDocument() {
        CWTextStyle title = cw_text_style_default();
        title.font_size = 30.0f;
        title.bold = 1;
        title.foreground = {32, 63, 112, 255};
        CWTextStyle body = cw_text_style_default();
        body.font_size = 13.0f;
        CWTextStyle accent = body;
        accent.bold = 1;
        accent.foreground = {183, 54, 83, 255};

        auto paragraph = cw_document_append_paragraph(document_, CW_ALIGN_CENTER, 4.0f, 20.0f);
        cw_paragraph_append_text(document_, paragraph, "ChantFlow", title);
        paragraph = cw_document_append_paragraph(document_, CW_ALIGN_LEFT, 0.0f, 14.0f);
        cw_paragraph_append_text(document_, paragraph,
                                 "A Qt editor powered by a portable ", body);
        cw_paragraph_append_text(document_, paragraph, "C layout engine", accent);
        cw_paragraph_append_text(document_, paragraph,
                                 ". Windows, Linux, and macOS consume the same pagination snapshots.", body);
        appendTable(true);
    }

    void relayout() {
        if (CWLayout *updated = cw_document_layout(document_)) installLayout(updated);
    }

    void installLayout(CWLayout *updated) {
        cw_layout_destroy(layout_);
        layout_ = updated;
    }

    CWDocument *document_ = nullptr;
    CWLayout *layout_ = nullptr;
};

class DocumentCanvas final : public QWidget {
public:
    DocumentCanvas(DocumentEngine *engine, std::function<void(CWTextTarget)> edit)
        : engine_(engine), edit_(std::move(edit)) {
        setAutoFillBackground(true);
        QPalette palette = this->palette();
        palette.setColor(QPalette::Window, QColor(225, 226, 229));
        setPalette(palette);
        refreshGeometry();
    }

    void documentChanged() { refreshGeometry(); update(); }

protected:
    void mouseDoubleClickEvent(QMouseEvent *event) override {
        const CWLayout *layout = engine_->layout();
        const QPointF pos = event->position();
        if (layout && event->button() == Qt::LeftButton && pos.y() >= topPadding_) {
            const CWPageSetup setup = cw_layout_page_setup(layout);
            const auto page = static_cast<size_t>((pos.y() - topPadding_) / (setup.height + pageGap_));
            const QPointF point = pos - pageOrigin(setup, page);
            CWTextTarget target{};
            if (point.y() < setup.height &&
                cw_layout_text_target_at(layout, page, point.x(), point.y(), &target)) {
                event->accept();
                edit_(target);
                return;
            }
        }
        QWidget::mouseDoubleClickEvent(event);
    }

    void paintEvent(QPaintEvent *) override {
        const CWLayout *layout = engine_->layout();
        if (!layout) return;
        const CWPageSetup setup = cw_layout_page_setup(layout);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::TextAntialiasing);
        for (size_t page = 0; page < cw_layout_page_count(layout); ++page) {
            const QPointF origin = pageOrigin(setup, page);
            const QRectF pageRect(origin, QSizeF(setup.width, setup.height));
            painter.fillRect(pageRect.translated(0, 4), QColor(0, 0, 0, 35));
            painter.fillRect(pageRect, Qt::white);
            painter.save();
            painter.translate(origin);
            for (size_t index = 0; index < cw_layout_item_count(layout, page); ++index) {
                if (const CWLayoutItem *item = cw_layout_item(layout, page, index))
                    drawItem(painter, *item);
            }
            painter.restore();
        }
    }

private:
    static QPointF pageOrigin(CWPageSetup setup, size_t page) {
        return QPointF(sidePadding_, topPadding_ + page * (setup.height + pageGap_));
    }

    void refreshGeometry() {
        const CWLayout *layout = engine_->layout();
        const CWPageSetup setup = layout ? cw_layout_page_setup(layout) : cw_page_setup_letter();
        const int pages = layout ? static_cast<int>(cw_layout_page_count(layout)) : 1;
        setFixedSize(static_cast<int>(setup.width + sidePadding_ * 2),
                     static_cast<int>(topPadding_ * 2 + pages * setup.height +
                                      std::max(0, pages - 1) * pageGap_));
    }

    static QFont itemFont(const CWLayoutItem &item) {
        QFont font(QString::fromUtf8(item.style.font_family ? item.style.font_family : "sans-serif"));
        font.setPointSizeF(item.style.font_size);
        font.setBold(item.style.bold);
        font.setItalic(item.style.italic);
        font.setUnderline(item.style.underline);
        return font;
    }

    static void drawText(QPainter &painter, const CWLayoutItem &item, QRectF rect, bool wrap) {
        if (item.style.background.a != 0) painter.fillRect(rect, qcolor(item.style.background));
        painter.setFont(itemFont(item));
        painter.setPen(qcolor(item.style.foreground));
        const QString text = QString::fromUtf8(item.text ? item.text : "");
        const int flags = Qt::AlignLeft | Qt::AlignTop | (wrap ? Qt::TextWordWrap : 0);
        painter.drawText(rect, flags, text);
    }

    static void drawItem(QPainter &painter, const CWLayoutItem &item) {
        const QRectF rect(item.x, item.y, item.width, item.height);
        if (item.type == CW_ITEM_TEXT) {
            if (item.text && !*item.text) {
                painter.setFont(itemFont(item));
                painter.setPen(Qt::gray);
                painter.drawText(rect, Qt::AlignLeft | Qt::AlignTop, QString(QChar(0x00B6)));
            } else {
                drawText(painter, item, rect, false);
            }
        } else if (item.type == CW_ITEM_TABLE_CELL) {
            painter.fillRect(rect, qcolor(item.fill));
            painter.setPen(QPen(QColor(120, 125, 135, 150), 0.7));
            painter.drawRect(rect);
            drawText(painter, item, rect.adjusted(6, 5, -6, -5), true);
        } else if (item.type == CW_ITEM_IMAGE) {
            QImage image;
            if (item.image_data && item.image_data_size <= INT_MAX)
                image.loadFromData(item.image_data, static_cast<int>(item.image_data_size));
            if (image.isNull()) image.load(QString::fromUtf8(item.resource ? item.resource : ""));
            if (!image.isNull()) {
                painter.drawImage(rect, image);
            } else {
                painter.setBrush(QColor(225, 237, 252));
                painter.setPen(QPen(QColor(80, 130, 190), 1, Qt::DashLine));
                painter.drawRoundedRect(rect, 6, 6);
                painter.setPen(QColor(70, 110, 165));
                painter.drawText(rect, Qt::AlignCenter, QStringLiteral("Image"));
            }
        }
    }

    DocumentEngine *engine_;
    std::function<void(CWTextTarget)> edit_;
    static constexpr qreal sidePadding_ = 36.0;
    static constexpr qreal topPadding_ = 28.0;
    static constexpr qreal pageGap_ = 28.0;
};

class EditorWindow final : public QMainWindow {
public:
    EditorWindow() {
        resize(940, 760);
        canvas_ = new DocumentCanvas(&engine_, [this](CWTextTarget target) { editText(target); });
        auto *scroll = new QScrollArea;
        scroll->setWidget(canvas_);
        scroll->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
        setCentralWidget(scroll);

        auto *toolbar = addToolBar(QStringLiteral("Formatting"));
        toolbar->setMovable(false);
        edit_ = new QLineEdit;
        edit_->setPlaceholderText(QStringLiteral("Add a paragraph"));
        edit_->setMinimumWidth(300);
        toolbar->addWidget(edit_);

        bold_ = new QToolButton;
        bold_->setText(QStringLiteral("B"));
        bold_->setCheckable(true);
        QFont boldFont = bold_->font();
        boldFont.setBold(true);
        bold_->setFont(boldFont);
        toolbar->addWidget(bold_);

        auto *color = new QPushButton(QStringLiteral("Color"));
        toolbar->addWidget(color);
        auto *addText = new QPushButton(QStringLiteral("Add Text"));
        toolbar->addWidget(addText);
        auto *addTable = new QPushButton(QStringLiteral("Table"));
        toolbar->addWidget(addTable);
        auto *addImage = new QPushButton(QStringLiteral("Image"));
        toolbar->addWidget(addImage);

        auto append = [this] {
            engine_.appendText(edit_->text(), bold_->isChecked(), textColor_);
            edit_->clear();
            refreshDocument();
        };
        connect(edit_, &QLineEdit::returnPressed, this, append);
        connect(addText, &QPushButton::clicked, this, append);
        connect(color, &QPushButton::clicked, this, [this] {
            const QColor choice = QColorDialog::getColor(textColor_, this, QStringLiteral("Text color"));
            if (choice.isValid()) textColor_ = choice;
        });
        connect(addTable, &QPushButton::clicked, this, [this] {
            engine_.appendTable();
            refreshDocument();
        });
        connect(addImage, &QPushButton::clicked, this, [this] {
            const QString path = QFileDialog::getOpenFileName(
                this, QStringLiteral("Choose an image"), QString(),
                QStringLiteral("Images (*.png *.jpg *.jpeg *.webp *.bmp *.gif)"));
            if (!path.isEmpty()) {
                engine_.appendImage(path);
                refreshDocument();
            }
        });

        auto *fileMenu = menuBar()->addMenu(QStringLiteral("&File"));
        auto *newAction = fileMenu->addAction(QStringLiteral("&New"));
        newAction->setShortcut(QKeySequence::New);
        auto *openAction = fileMenu->addAction(QStringLiteral("&Open…"));
        openAction->setShortcut(QKeySequence::Open);
        fileMenu->addSeparator();
        auto *saveAction = fileMenu->addAction(QStringLiteral("&Save"));
        saveAction->setShortcut(QKeySequence::Save);
        auto *saveAsAction = fileMenu->addAction(QStringLiteral("Save &As…"));
        saveAsAction->setShortcut(QKeySequence::SaveAs);
        connect(newAction, &QAction::triggered, this, [this] { newFile(); });
        connect(openAction, &QAction::triggered, this, [this] { openFile(); });
        connect(saveAction, &QAction::triggered, this, [this] { saveFile(); });
        connect(saveAsAction, &QAction::triggered, this, [this] { saveFileAs(); });

        refreshStatus();
        updateWindowTitle();
    }

    bool openPath(const QString &path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || !engine_.load(file.readAll())) {
            QMessageBox::critical(this, QStringLiteral("Open Document"),
                                  QStringLiteral("“%1” isn’t a valid ChantFlow document.")
                                      .arg(QFileInfo(path).fileName()));
            return false;
        }
        currentPath_ = QFileInfo(path).absoluteFilePath();
        modified_ = false;
        refreshDocument(false);
        return true;
    }

protected:
    void closeEvent(QCloseEvent *event) override {
        if (confirmSaveChanges()) event->accept();
        else event->ignore();
    }

private:
    static QString fileFilter() {
        return QStringLiteral("ChantFlow Documents (*.cfd)");
    }

    static bool hasDocumentSuffix(const QString &path) {
        return QFileInfo(path).suffix().compare(QStringLiteral("cfd"), Qt::CaseInsensitive) == 0;
    }

    void setModified(bool modified = true) {
        modified_ = modified;
        updateWindowTitle();
    }

    void updateWindowTitle() {
        const QString name = currentPath_.isEmpty() ? QStringLiteral("Untitled")
                                                    : QFileInfo(currentPath_).fileName();
        setWindowTitle(QStringLiteral("%1[*] — ChantFlow").arg(name));
        setWindowModified(modified_);
    }

    bool confirmSaveChanges() {
        if (!modified_) return true;
        const auto choice = QMessageBox::warning(
            this, QStringLiteral("Unsaved Changes"),
            QStringLiteral("Do you want to save changes to this document?"),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if (choice == QMessageBox::Cancel) return false;
        return choice == QMessageBox::Discard || saveFile();
    }

    void newFile() {
        if (!confirmSaveChanges()) return;
        engine_.reset();
        currentPath_.clear();
        setModified(false);
        refreshDocument(false);
    }

    void openFile() {
        if (!confirmSaveChanges()) return;
        const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Open ChantFlow Document"),
                                                          QString(), fileFilter());
        if (!path.isEmpty()) openPath(path);
    }

    bool saveFile() {
        return hasDocumentSuffix(currentPath_) ? writeFile(currentPath_) : saveFileAs();
    }

    bool saveFileAs() {
        QFileDialog dialog(this, QStringLiteral("Save ChantFlow Document"),
                           QFileInfo(currentPath_).path(), fileFilter());
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setFileMode(QFileDialog::AnyFile);
        dialog.setDefaultSuffix(QStringLiteral("cfd"));
        const QString name = currentPath_.isEmpty() ? QStringLiteral("Untitled")
                                                    : QFileInfo(currentPath_).completeBaseName();
        dialog.selectFile(name + QStringLiteral(".cfd"));
        while (dialog.exec() == QDialog::Accepted) {
            const QString path = dialog.selectedFiles().constFirst();
            if (hasDocumentSuffix(path)) return writeFile(path);
            QMessageBox::warning(this, QStringLiteral("Save Document"),
                                 QStringLiteral("ChantFlow documents use the .cfd extension."));
        }
        return false;
    }

    bool writeFile(const QString &path) {
        QByteArray data;
        QSaveFile file(path);
        if (!engine_.save(data) || !file.open(QIODevice::WriteOnly) || file.write(data) != data.size() ||
            !file.commit()) {
            QMessageBox::critical(this, QStringLiteral("Save Document"),
                                  QStringLiteral("The document couldn’t be saved."));
            return false;
        }
        currentPath_ = QFileInfo(path).absoluteFilePath();
        setModified(false);
        statusBar()->showMessage(QStringLiteral("Saved %1").arg(QFileInfo(path).fileName()), 3000);
        return true;
    }

    void refreshDocument(bool modified = true) {
        canvas_->documentChanged();
        if (modified) setModified();
        refreshStatus();
    }

    void refreshStatus() {
        const auto pages = static_cast<qulonglong>(cw_layout_page_count(engine_.layout()));
        statusBar()->showMessage(
            QStringLiteral("%1 %2  ·  Double-click a paragraph or cell to edit")
                .arg(pages).arg(pages == 1 ? QStringLiteral("page") : QStringLiteral("pages")));
    }

    void editText(CWTextTarget target) {
        const std::unique_ptr<CWTextEdit, decltype(&cw_text_edit_destroy)>
            edit(engine_.beginEdit(target), cw_text_edit_destroy);
        if (!edit) return;

        QDialog dialog(this);
        const bool isCell = target.type == CW_ITEM_TABLE_CELL;
        dialog.setWindowTitle(isCell ? QStringLiteral("Edit Table Cell") : QStringLiteral("Edit Paragraph"));
        dialog.resize(480, 300);
        auto *layout = new QVBoxLayout(&dialog);
        auto *editor = new QPlainTextEdit(QString::fromUtf8(cw_text_edit_text(edit.get())), &dialog);
        editor->setAccessibleName(isCell ? QStringLiteral("Cell text") : QStringLiteral("Paragraph text"));
        layout->addWidget(editor);
        auto *error = new QLabel(QStringLiteral("Couldn’t apply the text. Check the input and try again."), &dialog);
        error->setWordWrap(true);
        error->hide();
        layout->addWidget(error);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        buttons->button(QDialogButtonBox::Save)->setText(QStringLiteral("Apply"));
        layout->addWidget(buttons);

        auto stage = [&] {
            QString input = editor->document()->toRawText();
            input.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
            const QByteArray utf8 = input.toUtf8();
            const bool ok = !utf8.contains('\0') && cw_text_edit_update(edit.get(), utf8.constData());
            error->setVisible(!ok);
            return ok;
        };
        connect(editor, &QPlainTextEdit::textChanged, &dialog, [&] { stage(); });
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
            if (stage() && engine_.apply(edit.get())) dialog.accept();
            else error->show();
        });
        editor->setFocus();
        if (dialog.exec() == QDialog::Accepted) refreshDocument();
    }

    DocumentEngine engine_;
    DocumentCanvas *canvas_ = nullptr;
    QLineEdit *edit_ = nullptr;
    QToolButton *bold_ = nullptr;
    QColor textColor_{30, 30, 35};
    QString currentPath_;
    bool modified_ = false;
};

} // namespace

int main(int argc, char **argv) {
    QApplication application(argc, argv);
    QApplication::setApplicationName(QStringLiteral("ChantFlow"));
    QApplication::setOrganizationName(QStringLiteral("ChantFlow Project"));
    EditorWindow window;
    if (argc > 1) window.openPath(QString::fromLocal8Bit(argv[1]));
    window.show();
    return application.exec();
}
