#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// A remote with several push addresses: git sends to them one by one. A
// refusal moves on to the next address, but an address it cannot reach stops
// everything after it. This reads git's output and says how each address went,
// so the person does not have to work it out from the log.
// Returns an empty string when the output cannot be matched to the addresses.
inline QString summarizePushByAddress(const QStringList &addresses, const QString &gitOutput)
{
    struct Section {
        QString url;
        bool failed = false;
    };
    QList<Section> sections;
    QString lastFatal;
    for (const QString &line : gitOutput.split(QLatin1Char('\n'))) {
        if (line.startsWith(QLatin1String("To "))) {
            sections.append({line.mid(3).trimmed(), false});
        } else if (!sections.isEmpty() && (line.trimmed().startsWith(QLatin1String("! [")) ||
                                           line.startsWith(QLatin1String("error: failed to push")))) {
            sections.last().failed = true;
        } else if (line.startsWith(QLatin1String("fatal:")) && !line.contains(QLatin1String("expected 'acknowledgments'"))) {
            lastFatal = line.mid(6).trimmed();
        }
    }
    auto normal = [](QString url) {
        while (url.endsWith(QLatin1Char('/')))
            url.chop(1);
        return url;
    };
    const Section *found[64] = {};
    bool any = false;
    for (qsizetype i = 0; i < addresses.size() && i < 64; ++i) {
        for (const Section &s : sections) {
            if (normal(s.url) == normal(addresses[i])) {
                found[i] = &s;
                any = true;
            }
        }
    }
    if (!any)
        return {};
    QString text = QStringLiteral("Push addresses:");
    bool stopped = false;
    for (qsizetype i = 0; i < addresses.size() && i < 64; ++i) {
        text += QLatin1Char('\n');
        if (found[i]) {
            text += found[i]->failed ? QStringLiteral("  FAILED   %1 (refused)").arg(addresses[i])
                                     : QStringLiteral("  pushed   %1").arg(addresses[i]);
        } else if (!stopped) {
            stopped = true;
            text += QStringLiteral("  FAILED   %1 (%2)")
                        .arg(addresses[i], lastFatal.isEmpty() ? QStringLiteral("no answer") : lastFatal);
        } else {
            text += QStringLiteral("  not tried %1 (git stopped at the address before)").arg(addresses[i]);
        }
    }
    return text;
}
