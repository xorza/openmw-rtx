#include "cabinetpath.hpp"

#include <QDir>
#include <QLatin1Char>
#include <QLatin1String>
#include <QStringList>

std::optional<QString> Wizard::cabinetPath(
    const QString& destination, const QString& group, const QString& directory, const QString& file)
{
    // Begun at the folder itself, so a name that begins at the root is one inside it as well.
    QString inside = QStringList{ QStringLiteral("."), group, directory, file }.join(QLatin1Char('/'));
    inside.replace(QLatin1Char('\\'), QLatin1Char('/'));

    // Asked before the path is cleaned, which leaves the folder's own name last and a file made in its place.
    const QString name = inside.section(QLatin1Char('/'), -1);
    if (name.isEmpty() || name == QLatin1String(".") || name == QLatin1String(".."))
        return std::nullopt;

    inside = QDir::cleanPath(inside);
    if (inside.startsWith(QLatin1String("../")))
        return std::nullopt;

    return QDir::toNativeSeparators(destination + QLatin1Char('/') + inside);
}
