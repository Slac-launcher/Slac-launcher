#pragma once
#include <QApplication>
#include <QHash>
#include <QRegularExpression>
#include <QString>
#include <QVariant>
#include <QWidget>

inline bool g_lightTheme = false;

inline QString themed(QString css) {
    if (!g_lightTheme) return css;
    static const QHash<QString, QString> map = {
        {"#0d0f15", "#f3f4f9"}, {"#11131a", "#eceef5"}, {"#141720", "#ffffff"}, {"#151821", "#ffffff"},
        {"#161a25", "#ffffff"}, {"#171a24", "#ffffff"}, {"#181b26", "#ffffff"}, {"#1a1e29", "#eef0f8"},
        {"#1b1f2b", "#eef0f6"}, {"#1d212d", "#e6e9f1"}, {"#1f2330", "#e2e5ee"}, {"#1f2433", "#e9ecf4"},
        {"#20253a", "#e6e9f3"}, {"#222736", "#dfe3ec"}, {"#232838", "#e4e7f0"}, {"#252a39", "#dcdfe9"},
        {"#262a45", "#dcdff3"}, {"#262b3b", "#d6dae6"}, {"#2a3044", "#cdd2e0"}, {"#2f3550", "#cbd0e2"},
        {"#323953", "#bcc3d7"}, {"#363d57", "#b4bbd0"}, {"#4a4f8a", "#9198c4"},
        {"#eef1f8", "#171a26"}, {"#fdfdff", "#11131c"}, {"#9aa3b8", "#59617a"}, {"#747d95", "#767e94"},
        {"#aab3c9", "#4c5469"}, {"#aab4cb", "#4c5469"}, {"#8790a6", "#687089"}, {"#7d879c", "#767e94"},
        {"#5a6279", "#a5abba"}, {"#7d84b3", "#8a90c4"}, {"#6b7280", "#9ca2b2"},
        {"#c4baff", "#5636d8"}, {"#8b7bff", "#6a4cff"}, {"#8b9bff", "#4a5bd8"},
        {"#22c55e", "#15994a"}, {"#ff6b7a", "#d92d45"}, {"#ff6b70", "#d92d45"},
    };
    static const QRegularExpression hex("#[0-9a-fA-F]{6}");
    QString out;
    qsizetype last = 0;
    for (auto it = hex.globalMatch(css); it.hasNext();) {
        const auto m = it.next();
        out += css.mid(last, m.capturedStart() - last);
        out += map.value(m.captured().toLower(), m.captured());
        last = m.capturedEnd();
    }
    return out + css.mid(last);
}

inline void setThemedStyle(QWidget* w, const QString& css) {
    w->setProperty("slacCss", css);
    w->setStyleSheet(themed(css));
}

inline QString appStyleSheet();

inline void applyTheme() {
    qApp->setStyleSheet(appStyleSheet());
    for (QWidget* w : QApplication::allWidgets()) {
        const QVariant css = w->property("slacCss");
        if (css.isValid()) w->setStyleSheet(themed(css.toString()));
    }
}

inline QString appStyleSheet() {
    return themed(QStringLiteral(R"QSS(
* { font-family: "Segoe UI"; font-size: 10pt; color: #eef1f8; }
QMainWindow, QDialog { background: #0d0f15; }
QMessageBox, QInputDialog, QFileDialog { background: #11131a; }
QLabel { background: transparent; }
QLabel[role="muted"] { color: #9aa3b8; }
QLabel[role="small"] { color: #747d95; font-size: 9pt; }
QLabel[role="title"] { font-size: 22pt; font-weight: 700; }
QLabel[role="h2"] { font-size: 13pt; font-weight: 600; }
QLabel[role="logo"] { font-size: 22pt; font-weight: 800; color: #8b7bff; letter-spacing: 5px; }
QLabel[role="chip"] { background: rgba(124, 92, 255, 0.14); border: 1px solid rgba(124, 92, 255, 0.28);
                      border-radius: 12px; padding: 4px 12px; color: #c4baff; font-weight: 600; }
QLabel[role="code"] { font-size: 30pt; font-weight: 800; letter-spacing: 6px; color: #fdfdff;
                      background: #151821; border: 1px solid #2f3550; border-radius: 16px; padding: 16px 24px; }
QLabel[role="percent"] { font-size: 32pt; font-weight: 800; color: #fdfdff; }
QLabel[role="step"] { color: #aab3c9; }
QLabel[role="error"] { color: #ff6b7a; }
QLabel[role="placeholder"] { background: #1b1f2b; color: #aab3c9; border: 1px dashed #2f3550; border-radius: 14px;
                             padding: 14px 24px; font-size: 12pt; font-weight: 600; }
QFrame#sep { background: #1f2330; border: none; }
QWidget#card { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #181b26, stop:1 #141720);
               border: 1px solid #252a39; border-radius: 18px; }
QWidget#panel { background: #141720; border: 1px solid #222736; border-radius: 14px; }

QPushButton { background: #1b1f2b; border: 1px solid #262b3b; border-radius: 10px; padding: 8px 16px; font-weight: 500; }
QPushButton:hover { background: #232838; border-color: #363d57; }
QPushButton:pressed { background: #171a24; }
QPushButton:focus { outline: none; }
QPushButton:disabled { color: #5a6279; background: #151821; border-color: #1d212d; }
QPushButton[variant="primary"] { border: none; color: #ffffff; font-weight: 600;
    background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #7c5cff, stop:1 #4f7dff); }
QPushButton[variant="primary"]:hover {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #8d71ff, stop:1 #6690ff); }
QPushButton[variant="primary"]:pressed {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #6a4ae6, stop:1 #406ce6); }
QPushButton[variant="primary"]:disabled { background: #262a45; color: #7d84b3; }
QPushButton[variant="danger"] { color: #ff6b7a; }
QPushButton[variant="danger"]:hover { background: rgba(255, 92, 110, 0.12); border-color: rgba(255, 92, 110, 0.45); }
QPushButton[variant="tab"] { background: transparent; border: 1px solid transparent; color: #9aa3b8; font-weight: 600; }
QPushButton[variant="tab"]:hover { background: #1b1f2b; color: #eef1f8; }
QPushButton[variant="tab"]:checked { background: rgba(124, 92, 255, 0.16); border-color: rgba(124, 92, 255, 0.55); color: #fdfdff; }
QPushButton[variant="ghost"] { background: transparent; border: none; }
QPushButton[variant="ghost"]:hover { background: #1b1f2b; }
QPushButton[variant="account"] { background: #151821; border: 1px solid #252a39; border-radius: 22px; padding: 6px 18px 6px 8px; }
QPushButton[variant="account"]:hover { background: #1b1f2b; border-color: #363d57; }

QLineEdit, QSpinBox, QComboBox, QPlainTextEdit {
    background: #141720; border: 1px solid #252a39; border-radius: 10px; padding: 8px 12px;
    selection-background-color: #6d5cf0; }
QLineEdit:hover, QSpinBox:hover, QComboBox:hover, QPlainTextEdit:hover { border-color: #323953; }
QLineEdit:focus, QSpinBox:focus, QComboBox:focus, QPlainTextEdit:focus { border-color: #7c5cff; background: #161a25; }
QLineEdit:disabled, QSpinBox:disabled, QComboBox:disabled { color: #5a6279; background: #11131a; }
QSpinBox::up-button, QSpinBox::down-button { width: 0; border: none; }
QComboBox::drop-down { border: none; width: 28px; }
QComboBox QAbstractItemView { background: #171a24; border: 1px solid #2a3044; outline: 0;
                              selection-background-color: rgba(124, 92, 255, 0.35); padding: 6px; }

QMenu { background: #171a24; border: 1px solid #2a3044; padding: 6px; }
QMenu::item { padding: 7px 22px 7px 14px; border-radius: 8px; }
QMenu::item:selected { background: rgba(124, 92, 255, 0.28); }
QMenu::item:disabled { color: #5a6279; }
QMenu::separator { height: 1px; background: #252a39; margin: 5px 8px; }

QListWidget, QTreeWidget { background: #11131a; border: 1px solid #1f2330; border-radius: 14px;
                           outline: 0; padding: 6px; }
QListWidget::item { border-radius: 10px; margin: 2px 0; }
QListWidget::item:hover { background: #1a1e29; }
QListWidget::item:selected { background: rgba(124, 92, 255, 0.22); }
QListWidget::indicator { width: 16px; height: 16px; border-radius: 5px; border: 1px solid #363d57;
                         background: #0d0f15; margin-left: 8px; }
QListWidget::indicator:hover { border-color: #7c5cff; }
QListWidget::indicator:checked { background: #7c5cff; border-color: #7c5cff; }
QListWidget#nav { padding: 8px; background: transparent; border: none; }
QListWidget#nav::item { padding-left: 14px; font-weight: 600; color: #9aa3b8; }
QListWidget#nav::item:hover { background: #171a24; color: #eef1f8; }
QListWidget#nav::item:selected { color: #fdfdff;
    background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 rgba(124, 92, 255, 0.45), stop:1 rgba(79, 125, 255, 0.12)); }
QPlainTextEdit#console { background: #090a0f; color: #cfd6e6; border: 1px solid #1c2030; border-radius: 12px; padding: 10px;
                         font-family: "Cascadia Mono"; font-size: 9pt; }
QTextBrowser { background: transparent; border: none; selection-background-color: #6d5cf0; }
QSplitter::handle { background: transparent; }
QTreeWidget::item { padding: 6px 4px; border-radius: 8px; }
QTreeWidget::item:hover { background: #1a1e29; }
QTreeWidget::item:selected { background: rgba(124, 92, 255, 0.30); color: #fdfdff; }
QHeaderView::section { background: transparent; color: #8790a6; border: none;
                       border-bottom: 1px solid #1f2330; padding: 7px 8px; font-weight: 600; }

QRadioButton, QCheckBox { spacing: 9px; padding: 3px 0; }
QRadioButton:disabled, QCheckBox:disabled { color: #5a6279; }
QCheckBox::indicator { width: 17px; height: 17px; border-radius: 6px; border: 1px solid #363d57; background: #141720; }
QCheckBox::indicator:hover, QRadioButton::indicator:hover { border-color: #7c5cff; }
QCheckBox::indicator:checked { background: #7c5cff; border-color: #7c5cff; }
QRadioButton::indicator { width: 17px; height: 17px; border-radius: 9px; border: 1px solid #363d57; background: #141720; }
QRadioButton::indicator:checked { border-color: #7c5cff;
    background: qradialgradient(cx:0.5, cy:0.5, radius:0.5, fx:0.5, fy:0.5,
                                stop:0 #7c5cff, stop:0.45 #7c5cff, stop:0.55 #141720, stop:1 #141720); }
QRadioButton::indicator:disabled { border-color: #252a39; background: #141720; }

QScrollBar:vertical { background: transparent; width: 8px; margin: 3px 1px; }
QScrollBar::handle:vertical { background: #2a3044; border-radius: 3px; min-height: 36px; }
QScrollBar::handle:vertical:hover { background: #4a4f8a; }
QScrollBar:horizontal { background: transparent; height: 8px; margin: 1px 3px; }
QScrollBar::handle:horizontal { background: #2a3044; border-radius: 3px; min-width: 36px; }
QScrollBar::handle:horizontal:hover { background: #4a4f8a; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }

QProgressBar { background: #1b1f2b; border: none; border-radius: 4px; max-height: 8px; min-height: 8px; color: transparent; }
QProgressBar::chunk { border-radius: 4px;
    background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #7c5cff, stop:1 #4f9dff); }
QToolTip { background: #1b1f2b; color: #eef1f8; border: 1px solid #2f3550; border-radius: 8px; padding: 6px 10px; }
)QSS"));
}
