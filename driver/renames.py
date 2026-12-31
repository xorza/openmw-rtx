"""**What the fork calls upstream's files and names**, where it calls them otherwise. A rule of the tree's one spelling
(`normalize`), so `omw format` writes the fork's names and the merge reads upstream in them: an edit of upstream's to a
renamed line, or to a moved file, is no conflict.

A file that git finds moved by its likeness needs no row. One whose name others include does, and so does each name that
moved with it: a namespace whole where all of it went one way, else a name at a time."""

import re

# A file's path without its extension, as upstream has it and as the fork does.
_FILES = {
    "components/debug/debugdraw": "components/sceneutil/debugdraw",
    "components/debug/debugging": "components/startup/logging",
    "components/debug/gldebug": "components/sceneutil/gldebug",
    "components/files/qtconfigpath": "components/qtutil/configpath",
    "components/files/qtconversion": "components/qtutil/filepath",
    "components/l10n/qttranslations": "components/qtutil/translations",
    "components/misc/algorithm": "components/common/containers/algorithm",
    "components/misc/barrier": "apps/openmw/mwphysics/barrier",
    "components/misc/budgetmeasurement": "apps/openmw/mwphysics/budgetmeasurement",
    "components/misc/color": "components/lua/color",
    "components/misc/compression": "components/nav/store/compression",
    "components/misc/concepts": "components/esm/concepts",
    "components/misc/constants": "components/measures/constants",
    "components/misc/convert": "components/convert/convert",
    "components/misc/coordinateconverter": "components/esm/coordinateconverter",
    "components/misc/display": "components/framing/display",
    "components/misc/endianness": "components/common/bytes/endianness",
    "components/misc/finitevalues": "components/lua/finitevalues",
    "components/misc/frameratelimiter": "apps/openmw/mwgui/frameratelimiter",
    "components/misc/framestats": "components/debug/framestats",
    "components/misc/glmcompare": "components/common/math/glmcompare",
    "components/misc/glmio": "components/common/math/glmio",
    "components/misc/guarded": "components/threads/guarded",
    "components/misc/hash": "components/common/hash/hashcombine",
    "components/misc/helpviewer": "apps/launcher/helpviewer",
    "components/misc/math": "components/common/math/math",
    "components/misc/mathutil": "components/common/math/mathutil",
    "components/misc/messageformatparser": "components/common/text/messageformatparser",
    "components/misc/notnullptr": "components/common/language/notnullptr",
    "components/misc/objectpool": "apps/openmw/mwsound/objectpool",
    "components/misc/osguservalues": "components/sceneutil/osguservalues",
    "components/misc/pathgridutils": "apps/openmw/mwmechanics/pathgridutils",
    "components/misc/pathhelpers": "components/files/pathhelpers",
    "components/misc/resourcehelpers": "components/resource/resourcehelpers",
    "components/misc/rng": "components/common/random/rng",
    "components/misc/scalableicon": "components/qtutil/scalableicon",
    "components/misc/strings/algorithm": "components/common/text/algorithm",
    "components/misc/strings/conversion": "components/common/text/conversion",
    "components/misc/strings/format": "components/common/text/format",
    "components/misc/strings/lower": "components/common/text/lower",
    "components/misc/thread": "apps/openmw/mwsound/idlepriority",
    "components/misc/timeconvert": "components/platform/timeconvert",
    "components/misc/timer": "apps/openmw/mwmechanics/timer",
    "components/misc/tuplehelpers": "apps/openmw/mwworld/tuplehelpers",
    "components/misc/tuplemeta": "apps/openmw/mwworld/tuplemeta",
    "components/misc/utf8stream": "components/common/text/utf8stream",
    "components/misc/windows": "components/platform/windows",
    "components/vfs/bsaarchive": "components/bsa/bsaarchive",
    "components/vfs/qtconversion": "components/qtutil/vfspath",
    "components/vfs/registerarchives": "components/bsa/registerarchives",
    "apps/components_tests/misc/compression": "apps/components_tests/nav/compression",
    "apps/components_tests/misc/testconvertglm": "apps/components_tests/convert/testconvertglm",
    "apps/components_tests/misc/testendianness": "apps/components_tests/common/bytes/endianness",
    "apps/components_tests/misc/testglmexperimental": "apps/components_tests/lua/testglmexperimental",
    "apps/components_tests/misc/testglmio": "apps/components_tests/common/math/glmio",
    "apps/components_tests/misc/testmathutil": "apps/components_tests/common/math/mathutil",
    "apps/components_tests/misc/testosgglmequivalence": "apps/components_tests/common/math/osgequivalence",
    "apps/components_tests/misc/testresourcehelpers": "apps/components_tests/resource/testresourcehelpers",
    "apps/components_tests/misc/teststringops": "apps/components_tests/common/text/algorithm",
}

# A header the fork has no file of, whose names stand in another.
_MERGED = {"components/misc/float16.hpp": "components/common/math/halffloat.hpp"}


def _each(was: str, now: str, *names: str) -> dict[str, str]:
    return {f"{was}{name}": f"{now}{name}" for name in names}


# A name or a namespace, the longest that matches taken: a type is spelled bare and the rest with `Common`
# (`docs/architecture.md`, "What is general is `components/common`").
_NAMES = {
    "Misc::Convert": "Convert",
    "Misc::HelpViewer": "Launcher::HelpViewer",
    "Misc::ResourceHelpers": "Resource",
    "Misc::Rng": "Common::Rng",
    "Misc::StringUtils": "Common",
    "Misc::float16_t": "HalfFloat",
    **_each("Misc::StringUtils::", "", "CiCharLess", "CiComp", "CiEqual", "CiHash", "StringHash"),
    **_each("Misc::", "", "MessageFormatParser", "NotNullPtr"),
    **_each("Misc::", "Common::",
            "IS_BIG_ENDIAN", "IS_LITTLE_ENDIAN", "fromBigEndian", "fromLittleEndian", "swapEndiannessInplace",
            "swapEndiannessInplaceIf", "toBigEndian", "toLittleEndian",
            "hash2dCoord", "hashCombine", "forEachUnique", "partialBinarySearch",
            "distance2", "getVectorToLine", "length2", "makeRotation", "normalizeInPlace", "sign", "square",
            "isPowerOfTwo", "nextPowerOfTwo", "normalizeAngle", "rotateVec2f", "toEulerAnglesXZ", "toEulerAnglesZYX"),
    **_each("Misc::", "Debug::", "FrameClock", "FrameStats", "secondsBetween"),
    **_each("Misc::", "ESM::", "CoordinateConverter", "SameAsWithoutCvref", "makeCoordinateConverter",
            "makeCoordinateConverterImpl"),
    **_each("Misc::", "Files::", "findExtension", "getFileExtension", "getFileName", "stemFile"),
    **_each("Misc::", "Framing::", "getResolutionText"),
    **_each("Misc::", "LuaUtil::", "Color", "FiniteDouble", "FiniteFloat", "FiniteValue", "FiniteVec2f", "FiniteVec3f",
            "FiniteVec4f"),
    **_each("Misc::", "MWGui::", "FrameRateLimiter", "makeFrameRateLimiter"),
    **_each("Misc::", "MWMechanics::", "DeviatingPeriodicTimer", "TimerStatus", "distanceSquared", "getClosestPoint"),
    **_each("Misc::", "MWPhysics::", "Barrier", "BudgetMeasurement"),
    **_each("Misc::", "MWSound::", "ObjectPool", "ObjectPtr", "ObjectPtrDeleter", "setCurrentThreadIdlePriority"),
    **_each("Misc::", "MWWorld::", "TupleHasType", "TupleTypeIndex", "tupleForEach"),
    **_each("Misc::", "Nav::", "compress", "decompress"),
    **_each("Misc::", "Platform::", "fileTimeToString", "timeTToString", "timeToString", "toTimeT"),
    **_each("Misc::", "SceneUtil::", "OsgUserValues"),
    **_each("Misc::", "Threads::", "Locked", "ScopeGuarded"),
    **_each("Misc::", "QtUtil::", "ScalableIcon"),
    **_each("Debug::", "SceneUtil::", "DebugCustomDraw", "DebugDrawer", "DebugGroup", "DrawCall", "DrawShape",
            "EnableGLDebugOperation", "shouldDebugOpenGL"),
    **_each("Debug::", "Startup::", "Color", "LogListener", "getDebugLevel", "getLockedRawStderr", "getRawStderr",
            "getRawStdout", "setLogListener", "setupLogging", "wrapApplication"),
    **_each("Files::", "QtUtil::", "getActiveConfigPathsQString", "getUserConfigPathQString", "pathFromQString",
            "pathToQString"),
    **_each("L10n::", "QtUtil::", "AppTranslator", "ComponentsTranslator", "QtBaseAppTranslator",
            "installQtTranslations"),
    **_each("VFS::", "Bsa::", "BsaArchive", "BsaArchiveFile", "makeBsaArchive", "registerArchives"),
    **_each("VFS::Path::", "QtUtil::", "normalizedFromQString", "normalizedToQString"),
}

# The namespaces a moved file reopens, by the folder it moved to, and the one of that folder.
_NAMESPACES = {
    "components/qtutil/": (("Files", "L10n", "Misc", "VFS::Path"), "QtUtil"),
    "components/bsa/": (("VFS",), "Bsa"),
    "components/sceneutil/": (("Debug", "Misc"), "SceneUtil"),
    "components/startup/": (("Debug",), "Startup"),
    **{folder: (("Misc",), now) for folder, now in (
        ("components/common/", "Common"),
        ("components/debug/", "Debug"),
        ("components/esm/", "ESM"),
        ("components/files/", "Files"),
        ("components/framing/", "Framing"),
        ("components/lua/", "LuaUtil"),
        ("components/nav/store/", "Nav"),
        ("components/platform/", "Platform"),
        ("components/resource/", "Resource"),
        ("components/threads/", "Threads"),
        ("apps/launcher/", "Launcher"),
        ("apps/openmw/mwgui/", "MWGui"),
        ("apps/openmw/mwmechanics/", "MWMechanics"),
        ("apps/openmw/mwphysics/", "MWPhysics"),
        ("apps/openmw/mwsound/", "MWSound"),
        ("apps/openmw/mwworld/", "MWWorld"),
        ("apps/components_tests/common/", "Common"),
        ("apps/components_tests/nav/", "Nav"),
    )},
}

_EXTENSIONS = (".cpp", ".hpp")
_PATHS = {f"{was}{end}": f"{now}{end}" for was, now in _FILES.items() for end in _EXTENSIONS}
_WAS = {now: was for was, now in _PATHS.items()}

_NAME = re.compile(rf"(?<![\w:])(?:::)?({'|'.join(sorted(map(re.escape, _NAMES), key=len, reverse=True))})\b")

# Not where the namespace holds nothing but declarations of types, which are another file's.
_DECLARED = r"(?!\s*\{\s*(?:(?:class|struct)\s+\w+;\s*)+\})"


def path(name: str) -> str:
    """What the fork calls upstream's file `name`."""
    return _PATHS.get(name, name)


def was(name: str) -> str:
    """What upstream calls the fork's file `name`."""
    return _WAS.get(name, name)


def header(name: str) -> str:
    """The header that holds what upstream's header `name` holds."""
    return _MERGED.get(name, path(name))


def spelled(name: str, code: str) -> str:
    """`code`, a stretch of the file `name` that is no literal and no comment, in the fork's names."""
    code = _NAME.sub(lambda match: _NAMES[match.group(1)], code)
    if name in _WAS:
        for folder, (before, now) in _NAMESPACES.items():
            if name.startswith(folder):
                code = re.sub(rf"^namespace (?:{'|'.join(before)})(?=\s*\{{){_DECLARED}", f"namespace {now}", code,
                              flags=re.MULTILINE)
    return code
