#include <QtWidgets>
#include <QAudioOutput>
#include <QMediaPlayer>
#include <QVideoWidget>
#include <QImageReader>
#include <QClipboard>
#include <QMimeData>
#include <cerrno>
#include <cstdio>
#include <cstring>

static bool isVideo(const QString &path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == "mp4" || suffix == "webm";
}

class View : public QStackedWidget
{
    QStringList files;
    qsizetype index = 0;
    QLabel *image = new QLabel;
    QVideoWidget *video = new QVideoWidget;
    QAudioOutput audio;
    QMediaPlayer player;
    QImage original;

    QString current() const { return files.value(index); }

    void scaleImage()
    {
        if (!original.isNull())
            image->setPixmap(QPixmap::fromImage(original).scaled(
                contentsRect().size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }

    void showCurrent()
    {
        player.stop();
        player.setSource(QUrl());
        original = {};
        image->clear();
        const QString path = current();
        setWindowTitle(QFileInfo(path).fileName());
        if (isVideo(path)) {
            setCurrentWidget(video);
            player.setSource(QUrl::fromLocalFile(path));
            player.play();
        } else {
            setCurrentWidget(image);
            QImageReader reader(path);
            reader.setAutoTransform(true);
            original = reader.read();
            if (original.isNull())
                image->setText(reader.errorString());
            else
                scaleImage();
        }
        setFocus();
    }

    void advance(int step)
    {
        const auto next = index + step;
        if (next < 0 || next >= files.size())
            QApplication::beep();
        else {
            index = next;
            showCurrent();
        }
    }

    void dropCurrent()
    {
        files.removeAt(index);
        if (files.isEmpty()) {
            player.stop();
            close();
        } else {
            if (index == files.size())
                --index;
            showCurrent();
        }
    }

    void copyCurrent()
    {
        auto *clipboard = QGuiApplication::clipboard();
        if (isVideo(current())) {
            auto *mime = new QMimeData;
            mime->setUrls({QUrl::fromLocalFile(current())});
            clipboard->setMimeData(mime);
        } else if (!original.isNull()) {
            clipboard->setImage(original);
        }
    }

    // POSIX rename replaces an existing target atomically on one filesystem.
    bool relocate(const QString &target)
    {
        QFile source(current());
        if (QFileInfo(source.fileName()) == QFileInfo(target))
            return false;
        if (QFileInfo::exists(target)) {
            if (QMessageBox::question(this, "Overwrite?", target + " already exists. Overwrite?")
                    != QMessageBox::Yes)
                return false;
            if (std::rename(QFile::encodeName(current()).constData(),
                            QFile::encodeName(target).constData()) == 0)
                return true;
            const QString reason = QString::fromLocal8Bit(std::strerror(errno));
            QMessageBox::warning(this, "Overwrite failed", reason);
        } else {
            if (source.rename(target))
                return true;
            QMessageBox::warning(this, "Rename failed", source.errorString());
        }
        return false;
    }

    void renameCurrent()
    {
        QFileInfo info(current());
        bool ok;
        QString name = QInputDialog::getText(this, "Rename", "Name:", QLineEdit::Normal,
                                             info.completeBaseName(), &ok);
        if (!ok || name.isEmpty())
            return;
        if (name == info.completeBaseName())
            return;
        if (QFileInfo(name).suffix().isEmpty() && !info.suffix().isEmpty())
            name += "." + info.suffix();
        const QString target = info.dir().absoluteFilePath(name);
        if (relocate(target)) {
            files[index] = target;
            showCurrent();
        }
    }

    void moveCurrent()
    {
        QFileInfo info(current());
        QDir parent = info.dir();
        auto dirs = parent.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        bool ok;
        QString choice = QInputDialog::getItem(this, "Move", "Destination directory:",
                                               dirs, 0, true, &ok);
        if (!ok || choice.trimmed().isEmpty())
            return;
        QDir dest(parent.absoluteFilePath(choice));
        if (!dest.mkpath(".")) {
            QMessageBox::warning(this, "Move failed", dest.path());
            return;
        }
        if (relocate(dest.filePath(info.fileName())))
            dropCurrent();
    }

    void deleteCurrent()
    {
        QFile file(current());
        if (file.remove())
            dropCurrent();
        else
            QMessageBox::warning(this, "Delete failed", file.errorString());
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QStackedWidget::resizeEvent(event);
        scaleImage();
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        switch (event->key()) {
            case Qt::Key_G: {
                const QString key = event->text();
                if (files.isEmpty() || (key != "g" && key != "G"))
                    break;

                const qsizetype target = key == "g" ? 0 : files.size() - 1;
                if (index != target) {
                    index = target;
                    showCurrent();
                }
            break;
        }
        case Qt::Key_Right: case Qt::Key_K: case Qt::Key_L: case Qt::Key_N:
            advance(1); break;
        case Qt::Key_Left: case Qt::Key_H: case Qt::Key_J: case Qt::Key_P:
            advance(-1); break;
        case Qt::Key_C: copyCurrent(); break;
        case Qt::Key_R: renameCurrent(); break;
        case Qt::Key_M: moveCurrent(); break;
        case Qt::Key_D:
            if (event->modifiers() & Qt::ShiftModifier)
                deleteCurrent();
            break;
        case Qt::Key_Delete: deleteCurrent(); break;
        case Qt::Key_Q: close(); break;
        default: QStackedWidget::keyPressEvent(event);
        }
    }

public:
    explicit View(const QStringList &paths)
    {
        static const QSet<QString> images = {"png", "jpg", "jpeg", "webp", "bmp", "gif"};
        addWidget(image);
        addWidget(video);
        image->setAlignment(Qt::AlignCenter);
        image->setTextFormat(Qt::PlainText);
        image->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        video->setFocusPolicy(Qt::NoFocus);
        setFocusPolicy(Qt::StrongFocus);
        player.setVideoOutput(video);
        player.setAudioOutput(&audio);
        player.setLoops(QMediaPlayer::Infinite);
        connect(&player, &QMediaPlayer::errorOccurred, this,
                [this](QMediaPlayer::Error error, const QString &message) {
            if (error != QMediaPlayer::NoError && isVideo(current()) &&
                player.source() == QUrl::fromLocalFile(current())) {
                image->setText(message);
                setCurrentWidget(image);
            }
        });
        for (QString path : paths) {
            if (path.startsWith("~/"))
                path.replace(0, 1, QDir::homePath());
            QFileInfo info(path);
            if (info.isFile() && (isVideo(path) || images.contains(info.suffix().toLower())))
                files.append(info.absoluteFilePath());
        }
        if (!files.isEmpty())
            showCurrent();
    }

    bool empty() const { return files.isEmpty(); }
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const auto paths = app.arguments().mid(1);
    if (paths.isEmpty()) {
        std::fputs("USAGE: memeview file...\n", stderr);
        return 2;
    }
    View view(paths);
    if (view.empty()) {
        std::fputs("No supported media files.\n", stderr);
        return 1;
    }
    view.showMaximized();
    return app.exec();
}
