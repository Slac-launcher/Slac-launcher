#pragma once
#include <QDialog>
#include "launcher.hpp"

class QLabel;
class QLineEdit;
class QSpinBox;
class QCheckBox;

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(Launcher& launcher, QWidget* parent = nullptr);
    bool languageChanged() const { return languageChanged_; }

private:
    void save();
    Launcher& L;
    QLineEdit* java_ = nullptr;
    QSpinBox* memory_ = nullptr;
    QLineEdit* clientId_ = nullptr;
    QLineEdit* cfKey_ = nullptr;
    QCheckBox* discord_ = nullptr;
    QString lang_;
    QLabel* langLabel_ = nullptr;
    void pickLanguage();
    QString languageName(const QString& code) const;
    bool languageChanged_ = false;
};
