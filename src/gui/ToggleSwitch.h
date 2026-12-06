#pragma once
#include <QAbstractButton>
#include <QPainter>
#include <QVariantAnimation>
#include "Theme.h"

class ToggleSwitch : public QAbstractButton {
public:
    explicit ToggleSwitch(QWidget* parent = nullptr) : QAbstractButton(parent) {
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        anim_.setDuration(140);
        anim_.setEasingCurve(QEasingCurve::OutCubic);
        QObject::connect(&anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            pos_ = v.toDouble();
            update();
        });
        QObject::connect(this, &QAbstractButton::toggled, this, [this](bool on) {
            anim_.stop();
            anim_.setStartValue(pos_);
            anim_.setEndValue(on ? 1.0 : 0.0);
            anim_.start();
        });
    }

    void setCheckedNow(bool on) {
        const bool b = blockSignals(true);
        setChecked(on);
        blockSignals(b);
        anim_.stop();
        pos_ = on ? 1.0 : 0.0;
        update();
    }

    QSize sizeHint() const override { return {46, 24}; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        const QColor off = g_lightTheme ? QColor(196, 201, 216) : QColor(58, 63, 82), on(124, 92, 255);
        auto mix = [](const QColor& a, const QColor& b, double t) {
            return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                                    a.blueF() + (b.blueF() - a.blueF()) * t);
        };
        QColor track = mix(off, on, pos_);
        if (!isEnabled()) track.setAlphaF(0.45);
        p.setPen(Qt::NoPen);
        p.setBrush(track);
        p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
        const double d = r.height() - 6;
        const double x = r.left() + 3 + (r.width() - d - 6) * pos_;
        p.setBrush(QColor(255, 255, 255, isEnabled() ? 255 : 160));
        p.drawEllipse(QRectF(x, r.top() + 3, d, d));
        if (hasFocus()) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(139, 155, 255, 160), 1.5));
            p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
        }
    }

private:
    QVariantAnimation anim_;
    double pos_ = 0.0;
};
