#pragma once
#include <QDialog>
#include <QHash>
#include <QImage>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "launcher.hpp"
#include "mods.hpp"

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTextBrowser;

class ModsDialog : public QDialog {
    Q_OBJECT
public:
    ModsDialog(Launcher& launcher, const Instance& instance, ContentType type = ContentType::Mod,
               QWidget* parent = nullptr);
    bool changed() const { return changed_; }

protected:
    bool eventFilter(QObject* obj, QEvent* ev) override;

private:
    void setSource(ModSource src);
    void search();
    void rebuildList();
    void installSelected();
    void refreshBusy();
    void updateInstalled();
    void updateSelectionUi();
    void setSelected(const ModProject& p, bool on);

    void showDetails(int index);
    void renderDetails();
    void loadIcons(int token);
    void onIconLoaded(const QString& url, int token);
    QPixmap iconPixmap(const ModProject& p, int size) const;

    ModApi api() const { return ModApi{L.curseforgeKey()}; }

    Launcher& L;
    Instance inst_;
    ContentType type_ = ContentType::Mod;
    ModSource source_ = ModSource::Modrinth;
    bool changed_ = false;
    std::vector<ModProject> results_;
    std::vector<QLabel*> rowIcons_;
    std::map<std::string, ModProject> selected_;
    std::set<std::string> installedKeys_;
    std::map<std::string, ModDetails> details_;
    std::map<std::string, std::string> detailsErrors_;
    std::map<std::string, std::vector<ModVersion>> versions_;
    std::map<std::string, std::string> versionErrors_;
    std::map<std::string, std::string> chosenVersion_;
    void loadVersions(const ModProject& p);
    void fillVersionBox();
    int token_ = 0;
    int current_ = -1;
    bool searching_ = false;
    bool installing_ = false;
    bool fillingList_ = false;

    QPushButton* mrBtn_ = nullptr;
    QPushButton* cfBtn_ = nullptr;
    QLineEdit* query_ = nullptr;
    QPushButton* searchBtn_ = nullptr;
    QListWidget* list_ = nullptr;

    QStackedWidget* detailsStack_ = nullptr;
    QLabel* placeholder_ = nullptr;
    QPushButton* keyBtn_ = nullptr;
    QLabel* dIcon_ = nullptr;
    QLabel* dTitle_ = nullptr;
    QLabel* dAuthor_ = nullptr;
    QLabel* dStats_ = nullptr;
    QLabel* dDownloads_ = nullptr;
    QLabel* dCats_ = nullptr;
    QLabel* dVersion_ = nullptr;
    QLabel* dLinks_ = nullptr;
    QPushButton* dSelectBtn_ = nullptr;
    QComboBox* dVerBox_ = nullptr;
    QTextBrowser* dBody_ = nullptr;

    QLabel* status_ = nullptr;
    QLabel* installedLbl_ = nullptr;
    QLabel* selCount_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* clearBtn_ = nullptr;
    QPushButton* installBtn_ = nullptr;
};
