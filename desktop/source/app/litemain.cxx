/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <sal/main.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include <com/sun/star/beans/PropertyValue.hpp>
#include <com/sun/star/document/MacroExecMode.hpp>
#include <com/sun/star/document/UpdateDocMode.hpp>
#include <com/sun/star/frame/XLoadable.hpp>
#include <com/sun/star/frame/XStorable.hpp>
#include <com/sun/star/lang/XComponent.hpp>
#include <com/sun/star/lang/XMultiComponentFactory.hpp>
#include <com/sun/star/lang/XMultiServiceFactory.hpp>
#include <com/sun/star/ucb/UniversalContentBroker.hpp>
#include <com/sun/star/uno/Exception.hpp>
#include <com/sun/star/uno/Reference.hxx>
#include <comphelper/processfactory.hxx>
#include <comphelper/propertyvalue.hxx>
#include <comphelper/sequence.hxx>
#include <comphelper/diagnose_ex.hxx>
#include <cppu/EnvGuards.hxx>
#include <cppuhelper/bootstrap.hxx>
#include <osl/file.hxx>
#include <osl/module.hxx>
#include <osl/process.h>
#include <osl/thread.h>
#include <rtl/bootstrap.hxx>
#include <rtl/string.hxx>
#include <rtl/ustring.hxx>
#include <scdll.hxx>
#include <sddll.hxx>
#include <sfx2/app.hxx>
#include <swdll.hxx>
#include <tools/extendapplicationenvironment.hxx>
#include <unotools/ucbhelper.hxx>
#include <unotools/syslocaleoptions.hxx>
#include <vcl/svapp.hxx>
#include <vcl/svmain.hxx>

namespace
{
struct ConversionSpec
{
    const char* format;
    const char* documentService;
    const char* filterName;
};

constexpr ConversionSpec aSpecs[] = {
    { "doc", "com.sun.star.text.TextDocument", "MS Word 97" },
    { "docx", "com.sun.star.text.TextDocument", "Office Open XML Text" },
    { "xls", "com.sun.star.sheet.SpreadsheetDocument", "MS Excel 97" },
    { "xlsx", "com.sun.star.sheet.SpreadsheetDocument", "Calc MS Excel 2007 XML" },
    { "ppt", "com.sun.star.presentation.PresentationDocument", "MS PowerPoint 97" },
    { "pptx", "com.sun.star.presentation.PresentationDocument", "Impress MS PowerPoint 2007 XML" },
};

constexpr sal_uInt32 CFB_FREESECT = 0xFFFFFFFF;
constexpr sal_uInt32 CFB_DIFSECT = 0xFFFFFFFC;

struct CfbDirectoryEntry
{
    std::string name;
    sal_uInt8 objectType;
    sal_uInt32 leftSibling;
    sal_uInt32 rightSibling;
    sal_uInt32 child;
};

void printUsage(const char* program)
{
    std::cerr << "Usage: " << program << " --to FORMAT [--from FORMAT] [--outdir DIR] INPUT\n"
              << "\n"
              << "Formats: doc, docx, xls, xlsx, ppt, pptx\n"
              << "\n"
              << "Converts Office documents through LibreOffice's normal pipeline:\n"
              << "import filter -> document model -> export filter. Input type is normally\n"
              << "detected from the Office container structure; use --from only to force an\n"
              << "import filter.\n";
}

std::string toLowerAscii(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

const ConversionSpec* findSpecByFormat(const std::string& format)
{
    const std::string normalized = toLowerAscii(format);
    for (const auto& spec : aSpecs)
    {
        if (normalized == spec.format)
            return &spec;
    }
    return nullptr;
}

sal_uInt16 readUInt16LE(const unsigned char* p)
{
    return static_cast<sal_uInt16>(p[0]) | (static_cast<sal_uInt16>(p[1]) << 8);
}

sal_uInt32 readUInt32LE(const unsigned char* p)
{
    return static_cast<sal_uInt32>(p[0]) | (static_cast<sal_uInt32>(p[1]) << 8)
           | (static_cast<sal_uInt32>(p[2]) << 16)
           | (static_cast<sal_uInt32>(p[3]) << 24);
}

OUString toOUString(const std::string& value)
{
    return OUString(value.c_str(), value.size(), RTL_TEXTENCODING_UTF8);
}

OUString toAbsoluteFileURL(const std::string& path)
{
    OUString url;
    OUString absUrl;
    OUString cwd;
    const OUString systemPath = toOUString(path);

    if (osl::FileBase::getFileURLFromSystemPath(systemPath, url) != osl::FileBase::E_None)
        throw std::runtime_error("Unable to convert path to file URL: " + path);

    if (osl_getProcessWorkingDir(&cwd.pData) != osl_Process_E_None)
        throw std::runtime_error("Unable to get process working directory");

    if (osl::FileBase::getAbsoluteFileURL(cwd, url, absUrl) != osl::FileBase::E_None)
        throw std::runtime_error("Unable to make path absolute: " + path);

    return absUrl;
}

class BinaryFile
{
public:
    explicit BinaryFile(const OUString& url)
        : m_file(url)
    {
        if (m_file.open(osl_File_OpenFlag_Read) != osl::FileBase::E_None)
            throw std::runtime_error("Unable to open input file for detection");
        if (m_file.getSize(m_size) != osl::FileBase::E_None)
            throw std::runtime_error("Unable to get input file size");
    }

    ~BinaryFile() { m_file.close(); }

    sal_uInt64 size() const { return m_size; }

    bool readAt(sal_uInt64 offset, void* buffer, sal_uInt64 bytes)
    {
        if (offset > m_size || bytes > m_size - offset)
            return false;
        if (m_file.setPos(osl_Pos_Absolut, offset) != osl::FileBase::E_None)
            return false;

        sal_uInt64 bytesRead = 0;
        return m_file.read(buffer, bytes, bytesRead) == osl::FileBase::E_None
               && bytesRead == bytes;
    }

    bool readVector(sal_uInt64 offset, sal_uInt64 bytes, std::vector<unsigned char>& out)
    {
        if (bytes > static_cast<sal_uInt64>(std::numeric_limits<std::size_t>::max()))
            return false;

        out.assign(static_cast<std::size_t>(bytes), 0);
        return bytes == 0 || readAt(offset, out.data(), bytes);
    }

private:
    osl::File m_file;
    sal_uInt64 m_size = 0;
};

bool isCfbSectorId(sal_uInt32 sectorId)
{
    return sectorId < CFB_DIFSECT;
}

bool isZipPackage(BinaryFile& file)
{
    std::array<unsigned char, 4> signature{};
    return file.readAt(0, signature.data(), signature.size()) && signature[0] == 0x50
           && signature[1] == 0x4B && signature[2] == 0x03 && signature[3] == 0x04;
}

bool isCfbPackage(BinaryFile& file)
{
    constexpr std::array<unsigned char, 8> signature
        = { 0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1 };
    std::array<unsigned char, 8> header{};
    return file.readAt(0, header.data(), header.size()) && header == signature;
}

const ConversionSpec* specFromFamilyFlags(bool text, bool spreadsheet, bool presentation,
                                          bool ooxml)
{
    const int count = static_cast<int>(text) + static_cast<int>(spreadsheet)
                      + static_cast<int>(presentation);
    if (count != 1)
        return nullptr;

    if (text)
        return findSpecByFormat(ooxml ? "docx" : "doc");
    if (spreadsheet)
        return findSpecByFormat(ooxml ? "xlsx" : "xls");
    return findSpecByFormat(ooxml ? "pptx" : "ppt");
}

const ConversionSpec* detectZipSpec(BinaryFile& file)
{
    if (file.size() < 22)
        return nullptr;

    const sal_uInt64 searchSize = std::min<sal_uInt64>(file.size(), 65535 + 22);
    std::vector<unsigned char> tail;
    if (!file.readVector(file.size() - searchSize, searchSize, tail))
        return nullptr;

    sal_uInt64 endOfCentralDirectory = searchSize;
    for (sal_Int64 i = static_cast<sal_Int64>(searchSize) - 22; i >= 0; --i)
    {
        const unsigned char* p = tail.data() + i;
        if (readUInt32LE(p) == 0x06054B50)
        {
            const sal_uInt16 commentLength = readUInt16LE(p + 20);
            if (static_cast<sal_uInt64>(i) + 22 + commentLength == searchSize)
            {
                endOfCentralDirectory = static_cast<sal_uInt64>(i);
                break;
            }
        }
    }
    if (endOfCentralDirectory == searchSize)
        return nullptr;

    const unsigned char* eocd = tail.data() + endOfCentralDirectory;
    const sal_uInt64 centralDirectorySize = readUInt32LE(eocd + 12);
    const sal_uInt64 centralDirectoryOffset = readUInt32LE(eocd + 16);
    if (centralDirectoryOffset > file.size()
        || centralDirectorySize > file.size() - centralDirectoryOffset)
        return nullptr;

    bool text = false;
    bool spreadsheet = false;
    bool presentation = false;
    sal_uInt64 position = centralDirectoryOffset;
    const sal_uInt64 centralDirectoryEnd = centralDirectoryOffset + centralDirectorySize;

    while (position + 46 <= centralDirectoryEnd)
    {
        std::array<unsigned char, 46> header{};
        if (!file.readAt(position, header.data(), header.size())
            || readUInt32LE(header.data()) != 0x02014B50)
            break;

        const sal_uInt16 nameLength = readUInt16LE(header.data() + 28);
        const sal_uInt16 extraLength = readUInt16LE(header.data() + 30);
        const sal_uInt16 commentLength = readUInt16LE(header.data() + 32);
        const sal_uInt64 nameOffset = position + 46;
        const sal_uInt64 nextPosition
            = nameOffset + nameLength + extraLength + commentLength;
        if (nextPosition > centralDirectoryEnd)
            return nullptr;

        std::vector<unsigned char> nameBytes;
        if (!file.readVector(nameOffset, nameLength, nameBytes))
            return nullptr;
        const std::string name(reinterpret_cast<const char*>(nameBytes.data()), nameBytes.size());

        if (name == "word/document.xml")
            text = true;
        else if (name == "xl/workbook.xml")
            spreadsheet = true;
        else if (name == "ppt/presentation.xml")
            presentation = true;

        position = nextPosition;
    }

    return specFromFamilyFlags(text, spreadsheet, presentation, true);
}

bool readCfbSector(BinaryFile& file, sal_uInt32 sectorId, sal_uInt32 sectorSize,
                   std::vector<unsigned char>& out)
{
    if (!isCfbSectorId(sectorId))
        return false;
    const sal_uInt64 offset = 512 + static_cast<sal_uInt64>(sectorId) * sectorSize;
    if (offset < 512)
        return false;
    return file.readVector(offset, sectorSize, out);
}

std::string readCfbDirectoryName(const unsigned char* entry)
{
    const sal_uInt16 nameLength = readUInt16LE(entry + 64);
    if (nameLength < 2 || nameLength > 64 || (nameLength % 2) != 0)
        return std::string();

    std::string result;
    const sal_uInt16 characterCount = nameLength / 2 - 1;
    result.reserve(characterCount);
    for (sal_uInt16 i = 0; i < characterCount; ++i)
    {
        const sal_uInt16 ch = readUInt16LE(entry + i * 2);
        if (ch == 0)
            break;
        result.push_back(ch < 0x80 ? static_cast<char>(ch) : '?');
    }
    return result;
}

void inspectCfbTopLevelTree(const std::vector<CfbDirectoryEntry>& entries, sal_uInt32 root,
                            bool& text, bool& spreadsheet, bool& presentation)
{
    if (root >= entries.size())
        return;

    std::vector<unsigned char> visited(entries.size(), 0);
    std::vector<sal_uInt32> stack{ root };
    while (!stack.empty())
    {
        const sal_uInt32 index = stack.back();
        stack.pop_back();
        if (index >= entries.size() || visited[index])
            continue;

        visited[index] = 1;
        const CfbDirectoryEntry& entry = entries[index];
        if (entry.leftSibling != CFB_FREESECT)
            stack.push_back(entry.leftSibling);
        if (entry.rightSibling != CFB_FREESECT)
            stack.push_back(entry.rightSibling);

        if (entry.objectType != 2)
            continue;

        if (entry.name == "WordDocument")
            text = true;
        else if (entry.name == "Workbook" || entry.name == "Book")
            spreadsheet = true;
        else if (entry.name == "PowerPoint Document")
            presentation = true;
    }
}

const ConversionSpec* detectCfbSpec(BinaryFile& file)
{
    std::array<unsigned char, 512> header{};
    if (!file.readAt(0, header.data(), header.size()) || !isCfbPackage(file))
        return nullptr;

    const sal_uInt16 sectorShift = readUInt16LE(header.data() + 30);
    if (sectorShift < 9 || sectorShift > 12)
        return nullptr;

    const sal_uInt32 sectorSize = 1u << sectorShift;
    const sal_uInt32 fatSectorCount = readUInt32LE(header.data() + 44);
    const sal_uInt32 firstDirectorySector = readUInt32LE(header.data() + 48);
    const sal_uInt32 firstDifatSector = readUInt32LE(header.data() + 68);
    const sal_uInt32 difatSectorCount = readUInt32LE(header.data() + 72);
    if (fatSectorCount == 0 || fatSectorCount > 65536)
        return nullptr;

    std::vector<sal_uInt32> fatSectorIds;
    fatSectorIds.reserve(fatSectorCount);
    for (int i = 0; i < 109 && fatSectorIds.size() < fatSectorCount; ++i)
    {
        const sal_uInt32 sectorId = readUInt32LE(header.data() + 76 + i * 4);
        if (isCfbSectorId(sectorId))
            fatSectorIds.push_back(sectorId);
    }

    sal_uInt32 difatSector = firstDifatSector;
    std::vector<unsigned char> sector;
    for (sal_uInt32 i = 0;
         i < difatSectorCount && isCfbSectorId(difatSector)
         && fatSectorIds.size() < fatSectorCount && i < 4096;
         ++i)
    {
        if (!readCfbSector(file, difatSector, sectorSize, sector))
            return nullptr;

        const sal_uInt32 entriesPerDifatSector = sectorSize / 4 - 1;
        for (sal_uInt32 j = 0; j < entriesPerDifatSector && fatSectorIds.size() < fatSectorCount;
             ++j)
        {
            const sal_uInt32 sectorId = readUInt32LE(sector.data() + j * 4);
            if (isCfbSectorId(sectorId))
                fatSectorIds.push_back(sectorId);
        }
        difatSector = readUInt32LE(sector.data() + entriesPerDifatSector * 4);
    }
    if (fatSectorIds.size() < fatSectorCount)
        return nullptr;

    std::vector<sal_uInt32> fat;
    const sal_uInt32 fatEntriesPerSector = sectorSize / 4;
    fat.reserve(static_cast<std::size_t>(fatSectorCount) * fatEntriesPerSector);
    for (sal_uInt32 i = 0; i < fatSectorCount; ++i)
    {
        if (!readCfbSector(file, fatSectorIds[i], sectorSize, sector))
            return nullptr;

        for (sal_uInt32 j = 0; j < fatEntriesPerSector; ++j)
            fat.push_back(readUInt32LE(sector.data() + j * 4));
    }

    std::vector<CfbDirectoryEntry> entries;
    sal_uInt32 directorySector = firstDirectorySector;
    for (sal_uInt32 sectorsRead = 0; isCfbSectorId(directorySector) && sectorsRead < 4096;
         ++sectorsRead)
    {
        if (directorySector >= fat.size()
            || !readCfbSector(file, directorySector, sectorSize, sector))
            return nullptr;

        for (sal_uInt32 offset = 0; offset + 128 <= sectorSize; offset += 128)
        {
            const unsigned char* entry = sector.data() + offset;
            entries.push_back({ readCfbDirectoryName(entry), entry[66],
                                readUInt32LE(entry + 68), readUInt32LE(entry + 72),
                                readUInt32LE(entry + 76) });
            if (entries.size() > 65536)
                return nullptr;
        }

        directorySector = fat[directorySector];
    }
    if (entries.empty())
        return nullptr;

    bool text = false;
    bool spreadsheet = false;
    bool presentation = false;
    inspectCfbTopLevelTree(entries, entries[0].child, text, spreadsheet, presentation);
    return specFromFamilyFlags(text, spreadsheet, presentation, false);
}

std::string baseNameWithoutExtension(const std::string& path)
{
    std::string::size_type slash = path.find_last_of("/\\");
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    std::string::size_type dot = name.find_last_of('.');
    if (dot != std::string::npos)
        name.resize(dot);
    return name;
}

OUString buildOutputURL(const std::string& outDir, const std::string& input, const char* outputExt)
{
    std::string outputPath = outDir;
    if (!outputPath.empty() && outputPath.back() != '/' && outputPath.back() != '\\')
        outputPath += '/';
    outputPath += baseNameWithoutExtension(input);
    outputPath += '.';
    outputPath += outputExt;
    return toAbsoluteFileURL(outputPath);
}

OUString getExecutableDirURL()
{
    OUString executableUrl;
    if (!osl::Module::getUrlFromAddress(reinterpret_cast<oslGenericFunction>(getExecutableDirURL),
                                        executableUrl))
        throw std::runtime_error("Unable to locate executable URL");

    sal_Int32 lastSlash = executableUrl.lastIndexOf('/');
    if (lastSlash < 0)
        throw std::runtime_error("Executable URL does not contain a directory");

    return executableUrl.copy(0, lastSlash);
}

css::uno::Reference<css::uno::XComponentContext> bootstrap()
{
    const OUString executableDir = getExecutableDirURL();

#ifdef MACOSX
    const OUString resourcesDir = executableDir + "/../Resources";
#else
    const OUString resourcesDir = executableDir;
#endif

    rtl::Bootstrap::setIniFilename(resourcesDir + "/" SAL_CONFIGFILE("soffice"));

    tools::extendApplicationEnvironment();
    osl_setEnvironment(u"SAL_USE_VCLPLUGIN"_ustr.pData, u"svp"_ustr.pData);
    rtl::Bootstrap::set(u"SAL_USE_VCLPLUGIN"_ustr, u"svp"_ustr);

    css::uno::Reference<css::uno::XComponentContext> context(
        cppu::defaultBootstrap_InitialComponentContext());
    css::uno::Reference<css::lang::XMultiServiceFactory> serviceFactory(
        context->getServiceManager(), css::uno::UNO_QUERY_THROW);
    comphelper::setProcessServiceFactory(serviceFactory);

    css::ucb::UniversalContentBroker::create(context);
    return context;
}

void setLanguageAndLocale()
{
    SvtSysLocaleOptions localeOptions;
    localeOptions.SetLocaleConfigString(u"en-US"_ustr);
    localeOptions.SetUILocaleConfigString(u"en-US"_ustr);
    localeOptions.Commit();
}

const ConversionSpec* detectInputSpec(const OUString& inputUrl, const ConversionSpec& outputSpec)
{
    BinaryFile file(inputUrl);

    const ConversionSpec* detectedSpec = nullptr;
    if (isZipPackage(file))
        detectedSpec = detectZipSpec(file);
    else if (isCfbPackage(file))
        detectedSpec = detectCfbSpec(file);

    if (detectedSpec == nullptr)
        throw std::runtime_error("Unable to detect a supported Office input format");

    if (std::strcmp(detectedSpec->documentService, outputSpec.documentService) != 0)
        throw std::runtime_error("Detected input format and --to format are from different document families");

    return detectedSpec;
}

int convertDocument(const std::string& outDir, const std::string& input,
                    const ConversionSpec* pInputSpec, const ConversionSpec& outputSpec)
{
    const OUString inputUrl = toAbsoluteFileURL(input);
    const OUString outputUrl = buildOutputURL(outDir, input, outputSpec.format);
    if (pInputSpec == nullptr)
        pInputSpec = detectInputSpec(inputUrl, outputSpec);

    css::uno::Environment cppEnvironment(u"" CPPU_CURRENT_LANGUAGE_BINDING_NAME ""_ustr);
    cppu::EnvGuard environmentGuard(cppEnvironment);

    css::uno::Reference<css::uno::XComponentContext> context = bootstrap();
    setLanguageAndLocale();

    Application::EnableConsoleOnly();
    InitVCL();
    SfxApplication::GetOrCreate();
    ScDLL::Init();
    SwGlobals::ensure();
    SdDLL::Init();

    std::vector<css::beans::PropertyValue> loadPropertyVector{
        comphelper::makePropertyValue(u"URL"_ustr, inputUrl),
        comphelper::makePropertyValue(u"DocumentService"_ustr, toOUString(outputSpec.documentService)),
        comphelper::makePropertyValue(u"Hidden"_ustr, true),
        comphelper::makePropertyValue(u"ReadOnly"_ustr, true),
        comphelper::makePropertyValue(u"MacroExecutionMode"_ustr,
                                      sal_Int16(css::document::MacroExecMode::NEVER_EXECUTE)),
        comphelper::makePropertyValue(u"UpdateDocMode"_ustr,
                                      sal_Int16(css::document::UpdateDocMode::NO_UPDATE)),
    };
    if (pInputSpec != nullptr)
        loadPropertyVector.push_back(
            comphelper::makePropertyValue(u"FilterName"_ustr, toOUString(pInputSpec->filterName)));

    css::uno::Sequence<css::beans::PropertyValue> loadProperties
        = comphelper::containerToSequence(loadPropertyVector);

    css::uno::Reference<css::lang::XMultiComponentFactory> serviceManager(
        context->getServiceManager(), css::uno::UNO_SET_THROW);
    css::uno::Reference<css::lang::XComponent> component(
        serviceManager->createInstanceWithContext(toOUString(outputSpec.documentService), context),
        css::uno::UNO_QUERY_THROW);
    if (!component.is())
        throw std::runtime_error("Unable to create document model");

    css::uno::Reference<css::frame::XLoadable> loadable(component, css::uno::UNO_QUERY_THROW);
    loadable->load(loadProperties);
    loadable.clear();

    const css::uno::Sequence<css::beans::PropertyValue> storeProperties{
        comphelper::makePropertyValue(u"FilterName"_ustr, toOUString(outputSpec.filterName)),
        comphelper::makePropertyValue(u"Overwrite"_ustr, true),
    };

    css::uno::Reference<css::frame::XStorable> storable(component, css::uno::UNO_QUERY);
    if (!storable.is())
        throw std::runtime_error("Loaded component is not storable");

    storable->storeToURL(outputUrl, storeProperties);

    storable.clear();
    component->dispose();
    component.clear();

    serviceManager.clear();
    context.clear();
    return EXIT_SUCCESS;
}
}

SAL_IMPLEMENT_MAIN_WITH_ARGS(argc, argv)
{
    std::string outDir(".");
    std::string fromFormat;
    std::string toFormat;
    std::string input;

    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0)
        {
            printUsage(argv[0]);
            return EXIT_SUCCESS;
        }
        if (std::strcmp(argv[i], "--outdir") == 0)
        {
            if (i + 1 >= argc)
            {
                std::cerr << "--outdir requires a directory\n";
                printUsage(argv[0]);
                return EXIT_FAILURE;
            }
            outDir = argv[++i];
            continue;
        }
        if (std::strcmp(argv[i], "--from") == 0)
        {
            if (i + 1 >= argc)
            {
                std::cerr << "--from requires a format\n";
                printUsage(argv[0]);
                return EXIT_FAILURE;
            }
            fromFormat = argv[++i];
            continue;
        }
        if (std::strcmp(argv[i], "--to") == 0)
        {
            if (i + 1 >= argc)
            {
                std::cerr << "--to requires a format\n";
                printUsage(argv[0]);
                return EXIT_FAILURE;
            }
            toFormat = argv[++i];
            continue;
        }
        if (argv[i][0] == '-')
        {
            std::cerr << "Unsupported option: " << argv[i] << "\n";
            printUsage(argv[0]);
            return EXIT_FAILURE;
        }
        if (!input.empty())
        {
            std::cerr << "Only one input file is supported per invocation\n";
            printUsage(argv[0]);
            return EXIT_FAILURE;
        }
        input = argv[i];
    }

    if (input.empty())
    {
        std::cerr << "Missing input file\n";
        printUsage(argv[0]);
        return EXIT_FAILURE;
    }

    if (toFormat.empty())
    {
        std::cerr << "Missing required --to FORMAT\n";
        printUsage(argv[0]);
        return EXIT_FAILURE;
    }

    const ConversionSpec* outputSpec = findSpecByFormat(toFormat);
    if (outputSpec == nullptr)
    {
        std::cerr << "Unsupported --to format. Expected one of: doc, docx, xls, xlsx, ppt, pptx\n";
        return EXIT_FAILURE;
    }

    const ConversionSpec* inputSpec = nullptr;
    if (!fromFormat.empty())
    {
        inputSpec = findSpecByFormat(fromFormat);
        if (inputSpec == nullptr)
        {
            std::cerr
                << "Unsupported --from format. Expected one of: doc, docx, xls, xlsx, ppt, pptx\n";
            return EXIT_FAILURE;
        }

        if (std::strcmp(inputSpec->documentService, outputSpec->documentService) != 0)
        {
            std::cerr << "--from and --to must be formats from the same document family\n";
            return EXIT_FAILURE;
        }
    }

    try
    {
        return convertDocument(outDir, input, inputSpec, *outputSpec);
    }
    catch (const css::uno::Exception& e)
    {
        css::uno::Any caught = cppu::getCaughtException();
        if (!caught.hasValue())
            caught <<= e;
        std::cerr << "UNO exception: " << exceptionToString(caught) << "\n";
    }
    catch (const std::exception& e)
    {
        std::cerr << "Error: " << e.what() << "\n";
    }
    return EXIT_FAILURE;
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
