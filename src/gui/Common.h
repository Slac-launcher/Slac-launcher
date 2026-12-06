#pragma once
#include <QColor>
#include <QFont>
#include <QFrame>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QString>
#include <string>
#include "accounts.hpp"
#include "util.hpp"
#include "Theme.h"

inline QString T(const char* ru) { return QString::fromUtf8(tl(ru)); }

inline QString qs(const std::string& s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}
inline std::string ss(const QString& s) {
    const QByteArray b = s.toUtf8();
    return std::string(b.constData(), static_cast<size_t>(b.size()));
}
inline QString qpath(const fs::path& p) { return QString::fromStdWString(p.wstring()); }

inline QLabel* makeLabel(const QString& text, const char* role = nullptr, QWidget* parent = nullptr) {
    auto* l = new QLabel(text, parent);
    if (role) l->setProperty("role", role);
    return l;
}

inline QFrame* makeSeparator() {
    auto* f = new QFrame;
    f->setObjectName("sep");
    f->setFixedHeight(1);
    return f;
}

inline QPixmap avatarPixmap(const QString& name, const QColor& color, int size) {
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawEllipse(0, 0, size, size);
    p.setPen(Qt::white);
    QFont f = p.font();
    f.setBold(true);
    f.setPixelSize(static_cast<int>(size * 0.46));
    p.setFont(f);
    p.drawText(QRect(0, 0, size, size), Qt::AlignCenter, name.left(1).toUpper());
    return pm;
}

inline QColor accountColor(AccType t) {
    switch (t) {
        case AccType::Offline: return QColor("#6b7690");
        case AccType::ElyBy: return QColor("#14b8a6");
        case AccType::Microsoft: return QColor("#22a559");
    }
    return QColor("#6b7690");
}

inline QString accountTypeLabel(AccType t) {
    switch (t) {
        case AccType::Offline: return T("Офлайн");
        case AccType::ElyBy: return QStringLiteral("Ely.by");
        case AccType::Microsoft: return QStringLiteral("Microsoft");
    }
    return QString();
}

inline QColor loaderColor(const std::string& loader) {
    if (loader == "fabric") return QColor("#d9a441");
    if (loader == "quilt") return QColor("#a855f7");
    return QColor("#3b82f6");
}

inline QString loaderName(const std::string& loader) {
    if (loader == "fabric") return QStringLiteral("Fabric");
    if (loader == "quilt") return QStringLiteral("Quilt");
    if (loader == "forge") return QStringLiteral("Forge");
    if (loader == "neoforge") return QStringLiteral("NeoForge");
    return QStringLiteral("Vanilla");
}

class ElidedLabel : public QLabel {
public:
    using QLabel::QLabel;
    QSize minimumSizeHint() const override { return {0, QLabel::minimumSizeHint().height()}; }
    QSize sizeHint() const override { return {0, QLabel::sizeHint().height()}; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setPen(palette().color(foregroundRole()));
        p.setFont(font());
        const QString t = fontMetrics().elidedText(text(), Qt::ElideRight, width());
        p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, t);
    }
};

inline QString shortNumber(long long n) {
    if (n >= 1000000) return QString::number(n / 1000000.0, 'f', 1) + T(" млн");
    if (n >= 1000) return QString::number(n / 1000.0, 'f', 1) + T(" тыс.");
    return QString::number(n);
}
