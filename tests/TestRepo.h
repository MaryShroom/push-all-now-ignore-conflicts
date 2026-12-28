#pragma once

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QtGlobal>

// A throwaway git repository for tests. Git runs with no user or system
// configuration, so the results do not depend on whose machine this is.
class TestRepo
{
public:
    static void setUpEnvironment()
    {
        qputenv("GIT_CONFIG_GLOBAL", "/dev/null");
        qputenv("GIT_CONFIG_SYSTEM", "/dev/null");
        qputenv("GIT_AUTHOR_NAME", "Test");
        qputenv("GIT_AUTHOR_EMAIL", "test@example.com");
        qputenv("GIT_COMMITTER_NAME", "Test");
        qputenv("GIT_COMMITTER_EMAIL", "test@example.com");
    }

    explicit TestRepo(bool init = true)
    {
        if (init)
            git({"init", "-q", "-b", "main"});
    }

    bool isValid() const { return m_dir.isValid(); }
    // Canonical, because git prints the real path.
    QString path() const { return QFileInfo(m_dir.path()).canonicalFilePath(); }
    QString file(const QString &relative) const { return path() + '/' + relative; }

    QByteArray git(const QStringList &args, bool *ok = nullptr) const
    {
        QProcess process;
        process.setWorkingDirectory(m_dir.path());
        process.start("git", args);
        process.waitForFinished(30000);
        if (ok)
            *ok = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
        return process.readAllStandardOutput();
    }

    void write(const QString &relative, const QByteArray &content) const
    {
        const QString full = file(relative);
        QDir().mkpath(QFileInfo(full).path());
        QFile f(full);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            f.write(content);
    }

    QByteArray read(const QString &relative) const
    {
        QFile f(file(relative));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

    void commitAll(const QString &message) const
    {
        git({"add", "-A"});
        git({"commit", "-q", "-m", message});
    }

private:
    QTemporaryDir m_dir;
};
