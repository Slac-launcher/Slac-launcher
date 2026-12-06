#pragma once
#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

class GameLog : public QObject {
    Q_OBJECT
public:
    static GameLog& instance() {
        static GameLog log;
        return log;
    }

    QStringList lines(const QString& inst) const { return lines_.value(inst); }
    bool isRunning(const QString& inst) const { return running_.contains(inst); }
    bool hasSession(const QString& inst) const { return lines_.contains(inst); }
    bool anyRunning() const { return !running_.isEmpty(); }

    void append(const QString& inst, const QString& line) { append(inst, QStringList{line}); }
    void append(const QString& inst, const QStringList& batch) {
        if (batch.isEmpty()) return;
        QStringList& l = lines_[inst];
        l << batch;
        if (l.size() > kMaxLines) l.erase(l.begin(), l.begin() + (l.size() - kMaxLines));
        emit linesAdded(inst, batch);
    }
    void clear(const QString& inst) {
        lines_[inst].clear();
        emit cleared(inst);
    }
    void setRunning(const QString& inst, bool on) {
        if (on) running_.insert(inst);
        else running_.remove(inst);
        emit runningChanged(inst, on);
    }
    void requestStop(const QString& inst) { emit stopRequested(inst); }

signals:
    void linesAdded(const QString& inst, const QStringList& lines);
    void cleared(const QString& inst);
    void runningChanged(const QString& inst, bool running);
    void stopRequested(const QString& inst);

private:
    static constexpr int kMaxLines = 20000;
    QHash<QString, QStringList> lines_;
    QSet<QString> running_;
};
