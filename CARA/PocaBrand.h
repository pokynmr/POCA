// POCA Copyright (c) 2026, The Regents of The University of Colorado
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QIcon>
#include <QPainter>
#include <QSvgRenderer>
#include <QWidget>

namespace PocaBrand
{
inline QIcon icon()
{
    QSvgRenderer mark(QStringLiteral(":/cara/images/poca.svg"));
    QIcon icon;
    for (int size : {16, 24, 32, 48, 64, 128, 256})
    {
        QPixmap image(size, size);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        mark.render(&painter);
        painter.end();
        icon.addPixmap(image);
    }
    return icon;
}

inline void drawBanner(QPainter& painter)
{
    QSvgRenderer field(QStringLiteral(":/cara/images/splash.svg"));
    field.render(&painter, QRectF(0, 0, 560, 200));
    QSvgRenderer mark(QStringLiteral(":/cara/images/poca.svg"));
    mark.render(&painter, QRectF(32, 42, 116, 116));

    QFont font = painter.font();
    font.setBold(true);
    font.setPixelSize(58);
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(170, 104, QStringLiteral("POCA"));

    font.setBold(false);
    font.setPixelSize(17);
    painter.setFont(font);
    painter.setPen(QColor("#d3eeff"));
    painter.drawText(172, 139, QStringLiteral("CARA modernized by the POKY team"));
}

inline QPixmap splash(qreal dpr)
{
    QPixmap image(qRound(560 * dpr), qRound(200 * dpr));
    image.setDevicePixelRatio(dpr);
    QPainter painter(&image);
    drawBanner(painter);
    painter.end();
    return image;
}

class Banner : public QWidget
{
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        const qreal scale = qMin(width() / 560.0, height() / 200.0);
        painter.translate((width() - 560 * scale) / 2, (height() - 200 * scale) / 2);
        painter.scale(scale, scale);
        painter.setClipRect(0, 0, 560, 200);
        drawBanner(painter);
    }
};
}
