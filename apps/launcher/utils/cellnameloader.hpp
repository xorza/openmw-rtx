#pragma once

#include <QSet>
#include <QString>

#include <components/esm3/esmreader.hpp>

namespace Disk {
class FileSystem;
}

namespace ESM {
class ESMReader;
struct Cell;
} // namespace ESM

namespace ContentSelectorView {
class ContentSelector;
}

class CellNameLoader {

public:
    /**
     * Returns the names of all cells contained within the given content files
     * @param contentPaths the file paths of each content file to be examined
     * @return the names of all cells
     */
    QSet<QString> getCellNames(Disk::FileSystem& disk, const QStringList& contentPaths);

private:
    /**
     * Returns whether or not the given record is of type "Cell"
     * @param name The name associated with the record
     * @return whether or not the given record is of type "Cell"
     */
    bool isCellRecord(ESM::NAME& name);

    /**
     * Returns the name of the cell
     * @param esmReader the reader currently pointed to a loaded cell
     * @return the name of the cell
     */
    QString getCellName(ESM::ESMReader& esmReader);
};
