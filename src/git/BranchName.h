#pragma once

#include <QString>

// Why git would refuse this as a branch name, or an empty string when it
// would accept it. Follows `git check-ref-format --branch`, so the UI can
// explain a bad name while the user types, without running git.
inline QString gitBranchNameProblem(const QString &name)
{
    if (name.isEmpty())
        return QStringLiteral("The name is empty");
    if (name.startsWith(QLatin1Char('-')))
        return QStringLiteral("The name cannot start with '-'");
    if (name == QLatin1String("HEAD") || name == QLatin1String("@"))
        return QStringLiteral("'%1' is not allowed as a branch name").arg(name);
    if (name.startsWith(QLatin1Char('/')) || name.endsWith(QLatin1Char('/')))
        return QStringLiteral("The name cannot start or end with '/'");
    if (name.endsWith(QLatin1Char('.')))
        return QStringLiteral("The name cannot end with '.'");
    if (name.contains(QLatin1String("..")))
        return QStringLiteral("The name cannot contain '..'");
    if (name.contains(QLatin1String("@{")))
        return QStringLiteral("The name cannot contain '@{'");
    if (name.contains(QLatin1String("//")))
        return QStringLiteral("The name cannot contain '//'");

    for (const QChar ch : name) {
        const ushort c = ch.unicode();
        if (c < 0x20 || c == 0x7f)
            return QStringLiteral("The name cannot contain control characters");
        switch (c) {
        case ' ': return QStringLiteral("The name cannot contain spaces");
        case '~':
        case '^':
        case ':':
        case '?':
        case '*':
        case '[':
        case '\\':
            return QStringLiteral("The name cannot contain '%1'").arg(ch);
        default: break;
        }
    }

    const QStringList parts = name.split(QLatin1Char('/'));
    for (const QString &part : parts) {
        if (part.startsWith(QLatin1Char('.')))
            return QStringLiteral("A part of the name cannot start with '.'");
        if (part.endsWith(QLatin1String(".lock")))
            return QStringLiteral("A part of the name cannot end with '.lock'");
    }
    return {};
}
