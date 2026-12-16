// SPDX-License-Identifier: MIT
// Interactive end-to-end probe: logs coordinates actually delivered by Plasma.
#include <QApplication>
#include <QDateTime>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QWidget>
#include <cstdio>

class Target : public QWidget {
public:
    explicit Target(QString label) : label(std::move(label)) {
        setWindowTitle(QStringLiteral("RDP pointer probe ") + this->label);
        connect(&timer, &QTimer::timeout, this, [this] { ++frames; update(); });
        timer.start(1000);
    }
protected:
    void mousePressEvent(QMouseEvent *event) override {
        last = event->globalPosition();
        ++clicks;
        std::printf("POINTER label=%s x=%.2f y=%.2f width=%d height=%d click=%d\n",
                    label.toUtf8().constData(), last.x(), last.y(), width(), height(), clicks);
        std::fflush(stdout);
        update();
    }
    void keyPressEvent(QKeyEvent *event) override {
        if (event->key() == Qt::Key_Escape) close();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(), QColor(218, 237, 249));
        p.setPen(QColor(150, 180, 200));
        for (int x = 0; x < width(); x += 100) p.drawLine(x, 0, x, height());
        for (int y = 0; y < height(); y += 100) p.drawLine(0, y, width(), y);
        p.setPen(Qt::black);
        p.setFont(QFont(QStringLiteral("Monospace"), 20));
        p.drawText(30, 50, QStringLiteral("RDP pointer probe %1").arg(label));
        p.drawText(30, 90, QStringLiteral("Screen %1 x %2 | frame %3 | %4 UTC")
                              .arg(width()).arg(height()).arg(frames)
                              .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("HH:mm:ss"))));
        p.drawText(30, 130, QStringLiteral("Last click %1, %2 | count %3 | Esc closes probe")
                               .arg(last.x()).arg(last.y()).arg(clicks));
        p.setPen(QPen(Qt::red, 3));
        p.drawEllipse(QPoint(width() * 3 / 4, height() * 2 / 3), 20, 20);
    }
private:
    QString label;
    QTimer timer;
    QPointF last{-1, -1};
    int frames = 0;
    int clicks = 0;
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    Target target(argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("test"));
    target.showFullScreen();
    return app.exec();
}
