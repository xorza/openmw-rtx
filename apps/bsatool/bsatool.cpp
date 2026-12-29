#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <boost/program_options/parsers.hpp>
#include <boost/program_options/positional_options.hpp>
#include <boost/program_options/value_semantic.hpp>
#include <boost/program_options/variables_map.hpp>

#include <components/bsa/ba2dx10file.hpp>
#include <components/bsa/ba2gnrlfile.hpp>
#include <components/bsa/bsafile.hpp>
#include <components/bsa/compressedbsafile.hpp>
#include <components/files/configurationmanager.hpp>
#include <components/files/conversion.hpp>
#include <components/files/istreamptr.hpp>
#include <components/files/openfile.hpp>
#include <components/files/pathinside.hpp>
#include <components/misc/result.hpp>
#include <components/misc/strings/algorithm.hpp>
#include <components/misc/strings/conversion.hpp>
#include <components/platform/wholefile.hpp>

// Create local aliases for brevity
namespace bpo = boost::program_options;

namespace
{
    constexpr std::string_view sVersion = "1.1";

    struct Arguments
    {
        std::string mode;
        std::filesystem::path filename;
        std::filesystem::path extractfile;
        std::filesystem::path addfile;
        std::filesystem::path outdir;

        bool longformat{};
        bool fullpath{};
    };

    bool parseOptions(std::int32_t argc, char** argv, Arguments& info)
    {
        bpo::options_description desc(R"(Inspect and extract files from Bethesda BSA archives

Usages:
  bsatool list [-l] archivefile\n
      List the files presents in the input archive.

  bsatool extract [-f] archivefile [file_to_extract] [output_directory]
      Extract a file from the input archive.

  bsatool extractall archivefile [output_directory]
      Extract all files from the input archive.

  bsatool add [-a] archivefile file_to_add
      Add a file to the input archive.

  bsatool create [-c] archivefile
      Create an archive.
Allowed options)");

        auto addOption = desc.add_options();
        addOption("help,h", "print help message.");
        addOption("version,v", "print version information and quit.");
        addOption("long,l", "Include extra information in archive listing.");
        addOption("full-path,f", "Create directory hierarchy on file extraction (always true for extractall).");

        // input-file is hidden and used as a positional argument
        bpo::options_description hidden("Hidden Options");

        auto addHiddenOption = hidden.add_options();
        addHiddenOption("mode,m", bpo::value<std::string>(), "bsatool mode");
        addHiddenOption("input-file,i", bpo::value<Files::MaybeQuotedPathContainer>(), "input file");

        bpo::positional_options_description p;
        p.add("mode", 1).add("input-file", 3);

        // there might be a better way to do this
        bpo::options_description all;
        all.add(desc).add(hidden);

        bpo::variables_map variables;
        try
        {
            bpo::parsed_options validOpts = bpo::command_line_parser(argc, argv).options(all).positional(p).run();
            bpo::store(validOpts, variables);
        }
        catch (std::exception& e)
        {
            std::cout << "ERROR parsing arguments: " << e.what() << "\n\n" << desc << std::endl;
            return false;
        }

        bpo::notify(variables);

        if (variables.contains("help"))
        {
            std::cout << desc << std::endl;
            return false;
        }
        if (variables.contains("version"))
        {
            std::cout << "BSATool version " << sVersion << std::endl;
            return false;
        }
        if (!variables.contains("mode"))
        {
            std::cout << "ERROR: no mode specified!\n\n" << desc << std::endl;
            return false;
        }

        info.mode = variables["mode"].as<std::string>();
        if (!(info.mode == "list" || info.mode == "extract" || info.mode == "extractall" || info.mode == "add"
                || info.mode == "create"))
        {
            std::cout << std::endl << "ERROR: invalid mode \"" << info.mode << "\"\n\n" << desc << std::endl;
            return false;
        }

        if (!variables.contains("input-file"))
        {
            std::cout << "\nERROR: missing BSA archive\n\n" << desc << std::endl;
            return false;
        }
        auto inputFiles = variables["input-file"].as<Files::MaybeQuotedPathContainer>();

        // This call to u8string is redundant, but required to build on MSVC 14.26 due to implementation bugs.
        info.filename = inputFiles[0].u8string();

        // Default output to the working directory
        info.outdir = std::filesystem::current_path();

        if (info.mode == "extract")
        {
            if (inputFiles.size() < 2)
            {
                std::cout << "\nERROR: file to extract unspecified\n\n" << desc << std::endl;
                return false;
            }
            if (inputFiles.size() > 1)
                // This call to u8string is redundant, but required to build on MSVC 14.26 due to implementation bugs.
                info.extractfile = inputFiles[1].u8string();
            if (inputFiles.size() > 2)
                // This call to u8string is redundant, but required to build on MSVC 14.26 due to implementation bugs.
                info.outdir = inputFiles[2].u8string();
        }
        else if (info.mode == "add")
        {
            if (inputFiles.empty())
            {
                std::cout << "\nERROR: file to add unspecified\n\n" << desc << std::endl;
                return false;
            }
            if (inputFiles.size() > 1)
                // This call to u8string is redundant, but required to build on MSVC 14.26 due to implementation bugs.
                info.addfile = inputFiles[1].u8string();
        }
        else if (inputFiles.size() > 1)
            // This call to u8string is redundant, but required to build on MSVC 14.26 due to implementation bugs.
            info.outdir = inputFiles[1].u8string();

        info.longformat = variables.contains("long");
        info.fullpath = variables.contains("full-path");

        return true;
    }

    template <typename File>
    std::int32_t list(std::unique_ptr<File>& bsa, Arguments& info)
    {
        // List all files
        const auto& files = bsa->getList();
        for (const auto& file : files)
        {
            if (info.longformat)
            {
                // Long format
                std::ios::fmtflags f(std::cout.flags());
                std::cout << std::setw(50) << std::left << file.name();
                std::cout << std::setw(8) << std::left << std::dec << file.mFileSize;
                std::cout << "@ 0x" << std::hex << file.mOffset << std::endl;
                std::cout.flags(f);
            }
            else
                std::cout << file.name() << std::endl;
        }

        return 0;
    }

    /// Says that the archive's file `name` has no place in the output folder (`Files::pathInside`), and answers the
    /// status the run ends with.
    std::int32_t refuseName(const std::string_view name)
    {
        std::cout << "ERROR: '" << name << "' leads out of the output directory or names no file" << std::endl;
        return 3;
    }

    /// Writes what `from` holds as the file `target`, in folders made for it, and answers the status the run ends with
    /// where it could not, having said so, or nought. A failed write leaves no part of the file.
    std::int32_t writeFile(const std::filesystem::path& target, std::istream& from)
    {
        std::filesystem::create_directories(target.parent_path());

        const std::string bytes{ std::istreambuf_iterator<char>(from), std::istreambuf_iterator<char>() };
        const Result<void, Platform::IoError> written
            = Platform::writeWhole(target, bytes, Platform::Durability::Whole);
        if (!written.isOk())
        {
            std::cout << "ERROR: cannot write " << Files::pathToUnicodeString(target) << ": "
                      << written.error().mCode.message() << std::endl;
            return 3;
        }

        return 0;
    }

    template <typename File>
    std::int32_t extract(std::unique_ptr<File>& bsa, Arguments& info)
    {
        auto archivePath = info.extractfile.u8string();
        Misc::StringUtils::replaceAll(archivePath, u8"/", u8"\\");

        auto extractPath = info.extractfile.u8string();
        Misc::StringUtils::replaceAll(extractPath, u8"\\", u8"/");

        Files::IStreamPtr stream;
        // Get a stream for the file to extract
        for (auto it = bsa->getList().rbegin(); it != bsa->getList().rend(); ++it)
        {
            auto streamPath = Misc::StringUtils::stringToU8String(it->name());
            if (Misc::StringUtils::ciEqual(streamPath, archivePath)
                || Misc::StringUtils::ciEqual(streamPath, extractPath))
            {
                stream = bsa->getFile(&*it);
                break;
            }
        }
        if (!stream)
        {
            std::cout << "ERROR: file '" << Misc::StringUtils::u8StringToString(archivePath) << "' not found\n";
            std::cout << "In archive: " << Files::pathToUnicodeString(info.filename) << std::endl;
            return 3;
        }

        // Get the target path (the path the file will be extracted to)
        std::filesystem::path relPath(extractPath);

        const std::string name = Files::pathToUnicodeString(info.fullpath ? relPath : relPath.filename());
        const std::optional<std::filesystem::path> inside = Files::pathInside(info.outdir, name);
        if (!inside.has_value())
            return refuseName(name);

        // Write the file to disk
        std::cout << "Extracting " << Files::pathToUnicodeString(info.extractfile) << " to "
                  << Files::pathToUnicodeString(*inside) << std::endl;

        return writeFile(*inside, *stream);
    }

    template <typename File>
    std::int32_t extractAll(std::unique_ptr<File>& bsa, Arguments& info)
    {
        for (const auto& file : bsa->getList())
        {
            // Get the target path (the path the file will be extracted to)
            const std::optional<std::filesystem::path> inside = Files::pathInside(info.outdir, file.name());
            if (!inside.has_value())
                return refuseName(file.name());

            // Get a stream for the file to extract
            Files::IStreamPtr data = bsa->getFile(&file);

            // Write the file to disk
            std::cout << "Extracting " << Files::pathToUnicodeString(*inside) << std::endl;
            if (const std::int32_t status = writeFile(*inside, *data); status != 0)
                return status;
        }

        return 0;
    }

    template <typename File>
    std::int32_t add(std::unique_ptr<File>& bsa, Arguments& info)
    {
        const std::unique_ptr<std::ifstream> stream = Files::openBinaryInputFileStream(info.addfile);
        bsa->addFile(Files::pathToUnicodeString(info.addfile), *stream);

        return 0;
    }

    template <typename File>
    std::int32_t call(Arguments& info)
    {
        std::unique_ptr<File> bsa = std::make_unique<File>();
        if (info.mode == "create")
        {
            bsa->open(info.filename);
            return 0;
        }

        bsa->open(info.filename);

        if (info.mode == "list")
            return list(bsa, info);
        else if (info.mode == "extract")
            return extract(bsa, info);
        else if (info.mode == "extractall")
            return extractAll(bsa, info);
        else if (info.mode == "add")
            return add(bsa, info);
        else
        {
            std::cout << "Unsupported mode. That is not supposed to happen." << std::endl;
            return 1;
        }
    }
}

int main(std::int32_t argc, char** argv)
{
    try
    {
        Arguments info;
        if (!parseOptions(argc, argv, info))
            return 1;

        // Open file

        // TODO: add a version argument for this mode after compressed BSA writing is a thing
        if (info.mode == "create")
            return call<Bsa::BSAFile>(info);

        Bsa::BsaVersion bsaVersion = Bsa::BSAFile::detectVersion(info.filename);

        switch (bsaVersion)
        {
            case Bsa::BsaVersion::Unknown:
                break;
            case Bsa::BsaVersion::Uncompressed:
                return call<Bsa::BSAFile>(info);
            case Bsa::BsaVersion::Compressed:
                return call<Bsa::CompressedBSAFile>(info);
            case Bsa::BsaVersion::BA2GNRL:
                return call<Bsa::BA2GNRLFile>(info);
            case Bsa::BsaVersion::BA2DX10:
                return call<Bsa::BA2DX10File>(info);
        }

        throw std::runtime_error("Unrecognised BSA archive");
    }
    catch (std::exception& e)
    {
        std::cerr << "ERROR reading BSA archive\nDetails:\n" << e.what() << std::endl;
        return 2;
    }
}
