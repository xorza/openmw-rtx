#pragma once

#include <optional>

#include <QString>

namespace Wizard
{
    /// Where an installer's cabinet has one of its files stand under the folder `destination`, by the names the
    /// cabinet gives the file, its folder and its group, the last two empty where it has none; or nothing where
    /// those names lead out of `destination` or name a folder, which a cabinet is free to write.
    std::optional<QString> cabinetPath(
        const QString& destination, const QString& group, const QString& directory, const QString& file);
}
