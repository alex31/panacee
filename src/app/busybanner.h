// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QElapsedTimer>
#include <QFrame>
#include <QTimer>

class QLabel;
class QProgressBar;

// Bandeau « travail en cours » : roue animée, avancement et temps écoulé.
class BusyBanner : public QFrame {
    Q_OBJECT
public:
    explicit BusyBanner(QWidget *parent = nullptr);
    void start(const QString &label);
    void stop();
    void setProgress(int done, int total);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void updateText();
    QString m_label;
    int m_done = 0, m_total = 0;
    QElapsedTimer m_elapsed;
    QTimer m_tick;
    QLabel *m_text;
    QProgressBar *m_bar;
};
