// giftool - video/GIF tools. Requires Qt 6 and ffmpeg.
// Copyright (c) 2026 giftool contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtWidgets>

struct Field { QString label, value; };   // "a|b|c" = choice, "@" = file
struct Tool { QString name; QList<Field> fields; };

static const QList<Tool> TOOLS = {
    {"To GIF", {{"Width", "480"}, {"Frames/s", "12"}}},
    {"Resize", {{"Unit", "Pixels|Percent"}, {"Width", "480"}, {"Height", "270"}, {"Keep aspect ratio", "?"},
                {"Preset", "Custom|25%|50%|75%|150%|200%|1920 wide|1280 wide|640 wide|480 wide|320 wide"},
                {"Mode", "Stretch|Fit inside|Fill and crop|Pad with bars"}, {"Algorithm", "lanczos|bicubic|bilinear|neighbor"}}},
    {"Crop", {{"Width", "200"}, {"Height", "200"}, {"X", "0"}, {"Y", "0"}}},
    {"Rotate", {{"Direction", "90° right|90° left|180°|Flip horizontal|Flip vertical"}}},
    {"Reverse", {}},
    {"Loop", {{"Plays (GIF: 0 = forever)", "0"}}},
    {"Cut", {{"Start (s)", "0"}, {"Duration (s)", "3"}}},
    {"Filters", {{"Effect", "Grayscale|Sepia|Negative|Blur|Sharpen|Brighter|More contrast"}}},
    {"Watermark", {{"Text", "My GIF"}, {"or image", "@"},
                       {"Position", "bottom right|bottom left|top right|top left"}}},
    {"Speed", {{"Factor (0.5 to 4)", "2"}}},
    {"Mute", {}},
    {"Add sound", {{"Audio file", "@"}}},
    {"Compress", {{"GIF method", "Lossy GIF|Combined: duplicates + transparency + lossy|Color reduction|Color reduction + dither|"
                                 "Single color table for all frames|Remove duplicate frames|Remove every 2nd frame|Remove every 3rd frame|"
                                 "Remove every 4th frame|Optimize transparency|Coalesce (unoptimize)"},
                  {"Lossy level (20-200)", "80"}, {"Colors (2-256)", "128"},
                  {"Compression mode", "Manual (bitrate)|10 MB|WhatsApp (16 MB)|Discord (20 MB)|Email (25 MB)"},
                  {"Resolution", "Original|1080p|720p|480p|360p"}, {"Keep original aspect ratio", "?"},
                  {"Video bitrate (kbps)", "800"}, {"Bitrate in % of original", "%"},
                  {"Audio bitrate", "Copy original|128k|96k|64k|Remove audio"}, {"Output format", "MP4|MKV|WEBM"}}},
    {"Frames", {}},
    {"To MP4", {}},
};

// Each step is a program followed by its arguments.
static QList<QStringList> gifSteps(const QStringList &v, const QString &in, const QString &out, const QString &tmp) {
    QString m = v.value(0);
    QString lossy = "--lossy=" + QString::number(qBound(20, v.value(1).toInt(), 200));
    QString colors = QString::number(qBound(2, v.value(2).toInt(), 256));
    auto sicle = [&](const QString &from, QStringList opts) { return QStringList{"gifsicle"} + opts + QStringList{from, "-o", out}; };
    auto drop = [&](const QString &filter, const QString &to) {
        return QStringList{"ffmpeg", "-y", "-v", "error", "-i", in, "-filter_complex",
            "[0:v]" + filter + ",split[a][b];[a]palettegen[p];[b][p]paletteuse", "-fps_mode", "vfr", to};
    };
    if (m.startsWith("Lossy")) return {sicle(in, {"-O3", lossy})};
    if (m.startsWith("Combined")) return {drop("mpdecimate", tmp), sicle(tmp, {"-O3", lossy})};
    if (m == "Color reduction") return {sicle(in, {"-O2", "--no-dither", "--colors", colors})};
    if (m == "Color reduction + dither") return {sicle(in, {"-O2", "--dither", "--colors", colors})};
    if (m.startsWith("Single")) return {sicle(in, {"--colors", "256"})};
    if (m == "Remove duplicate frames") return {drop("mpdecimate", out)};
    if (m.startsWith("Remove every")) {
        int n = m.contains("2nd") ? 2 : m.contains("3rd") ? 3 : 4;
        return {drop(QString("select='mod(n+1\\,%1)'").arg(n), out)};
    }
    if (m.startsWith("Optimize")) return {sicle(in, {"-O3"})};
    return {sicle(in, {"--unoptimize"})};
}

static QStringList videoCompress(const QStringList &v, const QString &in, const QString &out, double seconds) {
    QString mode = v.value(3), res = v.value(4), audio = v.value(8);
    bool webm = out.endsWith(".webm");
    int kbps = v.value(6).toInt();
    if (!mode.startsWith("Manual") && seconds > 0) {
        double mb = QRegularExpression("(\\d+) MB").match(mode).captured(1).toDouble();
        if (audio == "Copy original") audio = "128k";
        kbps = int(mb * 8000 * 0.95 / seconds) - (audio == "Remove audio" ? 0 : QString(audio).remove('k').toInt());
    }
    QString rate = QString::number(qMax(50, kbps)) + "k";
    QString scale = "scale=trunc(iw/2)*2:trunc(ih/2)*2";
    if (res != "Original") {
        int h = QString(res).remove('p').toInt();
        scale = v.value(5) == "1" ? QString("scale=-2:%1").arg(h) : QString("scale=%1:%2").arg(h * 16 / 9 / 2 * 2).arg(h);
    }
    QStringList a{"ffmpeg", "-y", "-v", "error", "-i", in, "-vf", scale, "-c:v", webm ? "libvpx-vp9" : "libx264",
                  "-pix_fmt", "yuv420p", "-b:v", rate, "-maxrate", rate, "-bufsize", QString::number(qMax(50, kbps) * 2) + "k"};
    if (audio == "Remove audio") a << "-an";
    else if (audio == "Copy original" && !webm) a << "-c:a" << "copy";
    else a << "-c:a" << (webm ? "libopus" : "aac") << "-b:a" << (audio == "Copy original" ? "128k" : audio);
    return a << out;
}

// Builds the ffmpeg arguments for one tool. v = field values.
static QStringList command(const QString &tool, const QStringList &v, const QString &in,
                           const QString &out, const QString &mark, int loop) {
    bool gif = out.endsWith(".gif");
    auto num = [&](int i) { return QString::number(QString(v.value(i)).replace(',', '.').toDouble()); };
    QStringList pre, extra, post;
    QString vf, af;

    if (tool == "To GIF") vf = QString("fps=%1,scale=%2:-1:flags=lanczos").arg(num(1), num(0));
    else if (tool == "Resize") {
        QString w = num(1), h = num(2), mode = v.value(5), flags = ":flags=" + v.value(6);
        if (v.value(0) == "Percent") vf = QString("scale=iw*%1/100:ih*%2/100").arg(w, h) + flags;
        else {
            vf = QString("scale=%1:%2").arg(w, h) + flags;
            if (mode == "Fit inside") vf += ":force_original_aspect_ratio=decrease";
            if (mode == "Fill and crop") vf += QString(":force_original_aspect_ratio=increase,crop=%1:%2").arg(w, h);
            if (mode == "Pad with bars") vf += QString(":force_original_aspect_ratio=decrease,pad=%1:%2:(ow-iw)/2:(oh-ih)/2").arg(w, h);
        }
    }
    else if (tool == "Crop") vf = QString("crop=%1:%2:%3:%4").arg(num(0), num(1), num(2), num(3));
    else if (tool == "Rotate") vf = QMap<QString, QString>{{"90° right", "transpose=1"},
        {"90° left", "transpose=2"}, {"180°", "hflip,vflip"}, {"Flip horizontal", "hflip"},
        {"Flip vertical", "vflip"}}.value(v.value(0));
    else if (tool == "Reverse") { vf = "reverse"; af = "areverse"; }
    else if (tool == "Loop" && !gif) pre << "-stream_loop" << QString::number(qMax(1, v.value(0).toInt()) - 1);
    else if (tool == "Cut") pre << "-ss" << num(0) << "-t" << num(1);
    else if (tool == "Filters") vf = QMap<QString, QString>{{"Grayscale", "hue=s=0"},
        {"Sepia", "colorchannelmixer=.393:.769:.189:0:.349:.686:.168:0:.272:.534:.131"},
        {"Negative", "negate"}, {"Blur", "boxblur=3"}, {"Sharpen", "unsharp=5:5:1.5"},
        {"Brighter", "eq=brightness=0.1"}, {"More contrast", "eq=contrast=1.3"}}.value(v.value(0));
    else if (tool == "Speed") {
        double f = qBound(0.5, num(0).toDouble(), 4.0);
        vf = QString("setpts=PTS/%1").arg(f);
        af = f > 2 ? QString("atempo=2,atempo=%1").arg(f / 2) : QString("atempo=%1").arg(f);
    }
    else if (tool == "Mute") post << "-an";
    else if (tool == "Add sound") { extra << "-i" << v.value(0); post << "-map" << "0:v" << "-map" << "1:a" << "-shortest"; }
    QString chain = vf.isEmpty() ? "null" : vf;
    if (tool == "Watermark") {
        QString pos = v.value(2);
        QString x = pos.endsWith("right") ? "W-w-10" : "10";
        QString y = pos.startsWith("bottom") ? "H-h-10" : "10";
        extra << "-i" << mark;
        chain = QString("[0:v][1:v]overlay=%1:%2").arg(x, y);
    } else chain = "[0:v]" + chain;

    if (gif) chain += QString(",split[a][b];[a]palettegen[p];[b][p]paletteuse[v]");
    else chain += ",scale=trunc(iw/2)*2:trunc(ih/2)*2[v]";

    QStringList args = pre;
    args << "-i" << in << extra << "-filter_complex" << chain;
    if (tool == "Add sound") post[1] = "[v]";
    else {
        args << "-map" << "[v]";
        if (!gif && tool != "Mute") args << "-map" << "0:a?";
    }
    if (!gif && !af.isEmpty()) args << "-af" << af;
    args << post;
    if (gif) args << "-loop" << QString::number(loop);
    else args << "-c:v" << "libx264" << "-pix_fmt" << "yuv420p" << "-c:a" << "aac";
    return args << out;
}

// Simple line icons on a 24x24 grid: polylines separated by ';'.
static QIcon icon(int i) {
    static const char *shapes[] = {
        "3,5 21,5 21,19 3,19 3,5;10,9 15,12 10,15 10,9", "4,10 4,20 14,20 14,10 4,10;12,12 20,4;14,4 20,4 20,10",
        "7,2 7,17 22,17;2,7 17,7 17,22", "19,12 17,17 12,19 7,17 5,12 7,7 12,5 18,7;18,3 18,7 14,7",
        "11,6 4,12 11,18 11,6;20,6 13,12 20,18 20,6", "4,11 4,7 19,7;16,4 19,7 16,10;20,13 20,17 5,17;8,14 5,17 8,20",
        "5,4 17,17;19,4 7,17;4,19 6,17 8,19 6,21 4,19;16,19 18,17 20,19 18,21 16,19", "4,6 20,6 14,13 14,20 10,18 10,13 4,6",
        "12,3 18,13 17,18 12,21 7,18 6,13 12,3", "4,6 12,12 4,18 4,6;13,6 21,12 13,18 13,6",
        "3,9 7,9 12,5 12,19 7,15 3,15 3,9;15,9 21,15;21,9 15,15", "3,9 7,9 12,5 12,19 7,15 3,15 3,9;18,8 18,16;14,12 22,12",
        "4,4 10,10;10,5 10,10 5,10;20,20 14,14;14,19 14,14 19,14", "8,4 21,4 21,17;3,8 17,8 17,21 3,21 3,8",
        "6,3 14,3 19,8 19,21 6,21 6,3;10,11 15,14 10,17 10,11"};
    QPixmap pm(48, 48);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(2, 2);
    p.setPen(QPen(QColor("#ccc"), 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    for (const QString &line : QString(shapes[i]).split(';')) {
        QPolygonF poly;
        for (const QString &pt : line.split(' '))
            poly << QPointF(pt.section(',', 0, 0).toDouble(), pt.section(',', 1).toDouble());
        p.drawPolyline(poly);
    }
    p.end();
    return QIcon(pm);
}

// Rectangular app icon.
static QIcon appIcon() {
    QPixmap pm(256, 256);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#111"));
    p.drawRoundedRect(8, 48, 240, 160, 16, 16);
    p.setPen(QColor("#fff"));
    QFont f;
    f.setPixelSize(84);
    f.setBold(true);
    p.setFont(f);
    p.drawText(QRect(8, 48, 240, 160), Qt::AlignCenter, "GIF");
    p.end();
    return QIcon(pm);
}

class Window : public QWidget {
public:
    Window() {
        setWindowTitle("giftool");
        setAcceptDrops(true);
        resize(1150, 680);
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(32, 24, 32, 24);
        layout->setSpacing(18);
        auto *bar = new QHBoxLayout;
        stack = new QStackedWidget;

        for (const Tool &t : TOOLS) {
            auto *button = new QToolButton;
            button->setText(t.name);
            button->setIcon(icon(stack->count()));
            button->setIconSize({24, 24});
            button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
            button->setCheckable(true);
            button->setAutoExclusive(true);
            bar->addWidget(button);
            auto *page = new QWidget;
            auto *form = new QFormLayout(page);
            QList<QWidget *> inputs;
            for (const Field &f : t.fields) {
                if (f.value.contains('|')) {
                    auto *box = new QComboBox;
                    box->addItems(f.value.split('|'));
                    form->addRow(f.label, box);
                    inputs << box;
                    continue;
                }
                if (f.value == "?") {
                    auto *check = new QCheckBox(f.label);
                    check->setChecked(true);
                    form->addRow("", check);
                    inputs << check;
                    continue;
                }
                if (f.value == "%") {
                    auto *slider = new QSlider(Qt::Horizontal);
                    slider->setRange(5, 100);
                    slider->setValue(60);
                    form->addRow(f.label, slider);
                    inputs << slider;
                    continue;
                }
                auto *edit = new QLineEdit;
                inputs << edit;
                if (f.label == "Height" && t.name == "Resize") edit->setPlaceholderText("auto");
                if (f.value != "@") { edit->setText(f.value); form->addRow(f.label, edit); continue; }
                auto *pick = new QPushButton("…");
                auto *row = new QHBoxLayout;
                row->addWidget(edit);
                row->addWidget(pick);
                form->addRow(f.label, row);
                connect(pick, &QPushButton::clicked, this, [this, edit] {
                    QString p = QFileDialog::getOpenFileName(this, "Choose file");
                    if (!p.isEmpty()) edit->setText(p);
                });
            }
            int index = stack->addWidget(page);
            connect(button, &QToolButton::clicked, this, [this, index] { stack->setCurrentIndex(index); });
            if (index == 0) button->setChecked(true);
            fields << inputs;
            if (t.name == "Resize") setupResize();
            if (t.name == "Compress") {
                compressForm = form;
                auto *slider = static_cast<QSlider *>(inputs[7]);
                connect(slider, &QSlider::valueChanged, this, [this] { fillBitrate(); });
            }
        }

        auto *top = new QHBoxLayout;
        auto *open = new QPushButton("Open");
        undo = new QPushButton("Undo");
        auto *play = new QPushButton("Play externally");
        save = new QPushButton("Save As…");
        for (auto *b : {open, undo, play, save}) top->addWidget(b);
        preview = new QLabel("Drop a video or GIF here");
        preview->setAlignment(Qt::AlignCenter);
        preview->setMinimumSize(640, 360);
        apply = new QPushButton("Apply");
        status = new QLabel;
        status->setWordWrap(true);

        layout->addLayout(top);
        layout->addLayout(bar);
        layout->addWidget(preview, 1);
        layout->addWidget(stack);
        layout->addWidget(apply);
        layout->addWidget(status);

        connect(open, &QPushButton::clicked, this, [this] {
            load(QFileDialog::getOpenFileName(this, "Open", {},
                 "Videos and GIFs (*.mp4 *.mov *.mkv *.webm *.avi *.gif);;All files (*)"));
        });
        connect(apply, &QPushButton::clicked, this, [this] { runTool(); });
        connect(undo, &QPushButton::clicked, this, [this] { history.removeLast(); show_(); });
        connect(play, &QPushButton::clicked, this, [this] {
            if (!history.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(history.last()));
        });
        connect(save, &QPushButton::clicked, this, [this] { saveFile(); });
        update_();
    }

protected:
    void dragEnterEvent(QDragEnterEvent *e) override { if (e->mimeData()->hasUrls()) e->acceptProposedAction(); }
    void dropEvent(QDropEvent *e) override { load(e->mimeData()->urls().value(0).toLocalFile()); }

private:
    void fillBitrate() {
        const auto &w = fields[compressIndex()];
        int percent = static_cast<QSlider *>(w[7])->value();
        if (original > 0) static_cast<QLineEdit *>(w[6])->setText(QString::number(original * percent / 100));
        compressForm->labelForField(w[7])->setProperty("text", QString("Bitrate: %1% of %2 kbps").arg(percent).arg(original));
    }

    static int compressIndex() {
        for (int i = 0; i < TOOLS.size(); ++i) if (TOOLS[i].name == "Compress") return i;
        return 0;
    }

    // Show only the rows that fit the file type and read the original bitrate.
    void fillCompress(const QString &file) {
        bool gif = file.endsWith(".gif", Qt::CaseInsensitive);
        for (int row = 0; row < compressForm->rowCount(); ++row) compressForm->setRowVisible(row, gif == (row < 3));
        QProcess p;
        p.start("ffprobe", {"-v", "error", "-show_entries", "format=duration,bit_rate", "-of", "default=nw=1", file});
        p.waitForFinished(5000);
        QString text = QString::fromUtf8(p.readAllStandardOutput());
        auto value = [&](const QString &key) { return QRegularExpression(key + "=([0-9.]+)").match(text).captured(1).toDouble(); };
        seconds = value("duration");
        original = int(value("bit_rate") / 1000);
        fillBitrate();
    }

    void setupResize() {
        const auto &w = fields.last();
        unit = static_cast<QComboBox *>(w[0]);
        widthEdit = static_cast<QLineEdit *>(w[1]);
        heightEdit = static_cast<QLineEdit *>(w[2]);
        lock = static_cast<QCheckBox *>(w[3]);
        preset = static_cast<QComboBox *>(w[4]);
        connect(widthEdit, &QLineEdit::textEdited, this, [this] { sync(true); });
        connect(heightEdit, &QLineEdit::textEdited, this, [this] { sync(false); });
        connect(lock, &QCheckBox::toggled, this, [this](bool on) { if (on) sync(true); });
        connect(unit, &QComboBox::currentTextChanged, this, [this] { fillSize(); });
        connect(preset, &QComboBox::textActivated, this, [this](const QString &p) {
            if (p == "Custom") return;
            bool percent = p.endsWith('%');
            unit->setCurrentText(percent ? "Percent" : "Pixels");
            lock->setChecked(true);
            widthEdit->setText(p.section(percent ? '%' : ' ', 0, 0));
            sync(true);
        });
    }

    // Keeps the other side in proportion while "Keep aspect ratio" is checked.
    void sync(bool fromWidth) {
        if (!lock->isChecked() || source.isEmpty()) return;
        QLineEdit *from = fromWidth ? widthEdit : heightEdit, *to = fromWidth ? heightEdit : widthEdit;
        double value = from->text().toDouble();
        if (value <= 0) return;
        double ratio = unit->currentText() == "Percent" ? 1.0
            : fromWidth ? double(source.height()) / source.width() : double(source.width()) / source.height();
        to->setText(QString::number(qRound(value * ratio)));
    }

    void fillSize() {
        bool percent = unit->currentText() == "Percent";
        if (!percent && source.isEmpty()) return;
        widthEdit->setText(QString::number(percent ? 100 : source.width()));
        heightEdit->setText(QString::number(percent ? 100 : source.height()));
    }

    static QSize probe(const QString &file) {
        QProcess p;
        p.start("ffprobe", {"-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height",
                            "-of", "csv=p=0:s=x", file});
        p.waitForFinished(5000);
        QStringList d = QString::fromUtf8(p.readAllStandardOutput()).trimmed().split('x');
        return d.size() < 2 ? QSize() : QSize(d[0].toInt(), d[1].toInt());
    }

    void update_() {
        apply->setEnabled(!busy && !history.isEmpty());
        save->setEnabled(!busy && !history.isEmpty());
        undo->setEnabled(!busy && history.size() > 1);
    }

    void load(const QString &path) {
        if (path.isEmpty() || busy) return;
        history = {path};
        loop = 0;
        show_();
    }

    void runSteps(QList<QStringList> steps, std::function<void()> done) {
        QStringList step_ = steps.takeFirst();
        QString program = step_.takeFirst();
        start(program, step_, [this, steps, done] { if (steps.isEmpty()) done(); else runSteps(steps, done); });
    }

    void run(const QStringList &args, std::function<void()> done) {
        start("ffmpeg", QStringList{"-y", "-v", "error"} + args, done);
    }

    void start(const QString &program, const QStringList &args, std::function<void()> done) {
        busy = true;
        update_();
        status->setText("Working …");
        auto *p = new QProcess(this);
        connect(p, &QProcess::finished, this, [=, this](int code, QProcess::ExitStatus st) {
            busy = false;
            if (code == 0 && st == QProcess::NormalExit) { status->clear(); done(); }
            else status->setText("Error: " + QString::fromUtf8(p->readAllStandardError()).right(400));
            update_();
            p->deleteLater();
        });
        connect(p, &QProcess::errorOccurred, this, [=, this](QProcess::ProcessError err) {
            if (err != QProcess::FailedToStart) return;
            busy = false;
            status->setText(program + " not found. Please install it.");
            update_();
            p->deleteLater();
        });
        p->start(program, args);
    }

    void show_() {
        preview->clear();
        delete movie;
        movie = nullptr;
        update_();
        QString file = history.last();
        source = probe(file);
        fillSize();
        fillCompress(file);
        QString info = locale().formattedDataSize(QFileInfo(file).size());
        if (file.endsWith(".gif", Qt::CaseInsensitive)) {
            movie = new QMovie(file, {}, this);
            movie->jumpToFrame(0);
            QSize s = movie->currentImage().size();
            if (s.width() > 640 || s.height() > 360) movie->setScaledSize(s.scaled(640, 360, Qt::KeepAspectRatio));
            preview->setMovie(movie);
            movie->start();
            status->setText("GIF, " + info);
        } else {
            QString png = temp.filePath("preview.png");
            run({"-i", file, "-frames:v", "1", "-vf", "scale=640:360:force_original_aspect_ratio=decrease", png},
                [this, png, info] { preview->setPixmap(QPixmap(png)); status->setText("Video, " + info); });
        }
    }

    QString textImage(const QString &text) {
        QFont font;
        font.setPixelSize(28);
        font.setBold(true);
        QImage img(QFontMetrics(font).horizontalAdvance(text) + 12, 40, QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setFont(font);
        p.setPen(Qt::black);
        p.drawText(img.rect().translated(2, 2), Qt::AlignCenter, text);
        p.setPen(Qt::white);
        p.drawText(img.rect(), Qt::AlignCenter, text);
        p.end();
        QString path = temp.filePath("mark.png");
        img.save(path);
        return path;
    }

    void runTool() {
        int i = stack->currentIndex();
        QString tool = TOOLS[i].name, in = history.last();
        QStringList v;
        for (QWidget *w : fields[i]) {
            if (auto *box = qobject_cast<QComboBox *>(w)) v << box->currentText();
            else if (auto *check = qobject_cast<QCheckBox *>(w)) v << (check->isChecked() ? "1" : "0");
            else if (auto *slider = qobject_cast<QSlider *>(w)) v << QString::number(slider->value());
            else v << static_cast<QLineEdit *>(w)->text();
        }
        bool gif = in.endsWith(".gif", Qt::CaseInsensitive);
        if (tool == "Frames") {
            QString dir = QFileDialog::getExistingDirectory(this, "Folder for frames");
            if (dir.isEmpty()) return;
            QDir sub(dir);
            QString name = "frames_" + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
            sub.mkdir(name);
            run({"-i", in, "-fps_mode", "passthrough", sub.filePath(name) + "/%05d.png"},
                [this, name] { status->setText("Frames saved to " + name); });
            return;
        }
        if (gif && (tool == "Mute" || tool == "Add sound")) {
            status->setText("GIFs have no sound. Apply \"To MP4\" first.");
            return;
        }
        if (tool == "Add sound" && !QFile::exists(v.value(0))) { status->setText("Please choose an audio file."); return; }
        if (tool == "Loop" && gif) {
            int n = v.value(0).toInt();
            loop = n <= 0 ? 0 : n == 1 ? -1 : n - 1;
        }
        if (tool == "Compress") {
            QString ext = gif ? "gif" : v.value(9).toLower();
            QString out = temp.filePath(QString("step%1.%2").arg(++step).arg(ext));
            QList<QStringList> steps = gif ? gifSteps(v, in, out, temp.filePath("tmp.gif"))
                                           : QList<QStringList>{videoCompress(v, in, out, seconds)};
            qint64 before = QFileInfo(in).size();
            runSteps(steps, [this, out, before] {
                history << out;
                show_();
                QString size = locale().formattedDataSize(before) + " → " + locale().formattedDataSize(QFileInfo(out).size());
                QTimer::singleShot(800, this, [this, size] { status->setText(size); });
            });
            return;
        }
        QString mark;
        if (tool == "Watermark") mark = QFile::exists(v.value(1)) ? v.value(1) : textImage(v.value(0));
        bool outGif = tool == "To GIF" || (gif && tool != "To MP4");
        QString out = temp.filePath(QString("step%1.%2").arg(++step).arg(outGif ? "gif" : "mp4"));
        run(command(tool, v, in, out, mark, loop), [this, out] { history << out; show_(); });
    }

    void saveFile() {
        QString ext = QFileInfo(history.last()).suffix();
        QString target = QFileDialog::getSaveFileName(this, "Save As…", "result." + ext, "*." + ext);
        if (!target.isEmpty() && QFileInfo(target).suffix().compare(ext, Qt::CaseInsensitive) != 0) target += "." + ext;
        if (target.isEmpty() || QFileInfo(target) == QFileInfo(history.last())) return;
        QFile::remove(target);
        status->setText(QFile::copy(history.last(), target) ? "Saved: " + target
                                                            : "Saving failed.");
    }

    QTemporaryDir temp;
    QStringList history;
    QList<QList<QWidget *>> fields;
    QStackedWidget *stack;
    QComboBox *unit, *preset;
    QLineEdit *widthEdit, *heightEdit;
    QCheckBox *lock;
    QSize source;
    QFormLayout *compressForm = nullptr;
    double seconds = 0;
    int original = 0;
    QLabel *preview, *status;
    QPushButton *apply, *save, *undo;
    QMovie *movie = nullptr;
    bool busy = false;
    int step = 0, loop = 0;
};

#ifndef GIFTOOL_TEST
int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setStyle("Fusion");
    QFont font("Inter");
    font.setStyleHint(QFont::SansSerif);
    font.setPointSize(10);
    font.setWeight(QFont::Light);
    app.setFont(font);
    app.setStyleSheet(R"(
        QWidget { background: #111; color: #ccc; }
        QPushButton, QToolButton { border: none; border-bottom: 1px solid transparent; padding: 6px 4px; color: #888; }
        QPushButton:hover, QToolButton:hover { color: #fff; }
        QPushButton:checked, QToolButton:checked { color: #fff; border-bottom: 1px solid #fff; }
        QPushButton:disabled, QToolButton:disabled { color: #444; }
        QLineEdit, QComboBox { border: none; border-bottom: 1px solid #333; padding: 4px 0; }
        QLineEdit:focus, QComboBox:focus { border-bottom: 1px solid #ccc; }
    )");
    app.setDesktopFileName("giftool");
#ifdef Q_OS_MACOS
    // Apps started from Finder don't see Homebrew's folders.
    qputenv("PATH", qgetenv("PATH") + ":/opt/homebrew/bin:/usr/local/bin");
#endif
    app.setWindowIcon(appIcon());
    Window w;
    w.show();
    return app.exec();
}
#endif
