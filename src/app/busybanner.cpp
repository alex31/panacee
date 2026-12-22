// SPDX-License-Identifier: GPL-3.0-or-later
#include "busybanner.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>

namespace { constexpr int kWheel = 22; }

BusyBanner::BusyBanner(QWidget *parent) : QFrame(parent)
{
    m_text = new QLabel;
    QFont f = font();
    f.setBold(true);
    m_text->setFont(f);
    m_bar = new QProgressBar;
    m_bar->setTextVisible(false);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(12 + kWheel + 10, 8, 12, 8); // la roue est peinte à gauche
    layout->addWidget(m_text);
    layout->addWidget(m_bar, 1);
    m_tick.setInterval(40);
    connect(&m_tick, &QTimer::timeout, this, [this] {
        updateText();
        update();
    });
    hide();
}

void BusyBanner::start(const QString &label)
{
    m_label = label;
    m_elapsed.start();
    m_tick.start();
    updateText();
    show();
}

void BusyBanner::stop()
{
    m_tick.stop();
    hide();
}

void BusyBanner::setProgress(int done, int total)
{
    m_done = done;
    m_total = total;
    // Un seul morceau : durée inconnue, barre animée.
    m_bar->setRange(0, total > 1 ? total : 0);
    m_bar->setValue(done);
}

void BusyBanner::updateText()
{
    const int seconds = int(m_elapsed.elapsed() / 1000);
    m_text->setText(m_total > 1 ? tr("%1  %2 passages sur %3 – %4 s").arg(m_label).arg(m_done).arg(m_total).arg(seconds)
                                : tr("%1  %2 s").arg(m_label).arg(seconds));
}

void BusyBanner::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor accent = palette().color(QPalette::Highlight);
    QColor back = accent;
    back.setAlpha(45);
    p.fillRect(rect(), back);
    const QRectF wheel(12, (height() - kWheel) / 2.0, kWheel, kWheel);
    QColor track = accent;
    track.setAlpha(70);
    p.setPen(QPen(track, 3));
    p.drawEllipse(wheel.adjusted(2, 2, -2, -2));
    p.setPen(QPen(accent, 3, Qt::SolidLine, Qt::RoundCap));
    const int angle = int(m_elapsed.elapsed() * 360 / 1000 % 360);
    p.drawArc(wheel.adjusted(2, 2, -2, -2), -angle * 16, 100 * 16);
}
