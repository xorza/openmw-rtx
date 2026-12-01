#include "tracetuple.hpp"

#include "tracesubject.hpp"

namespace Rtx
{
    TraceTuple TraceTuple::resolve(const TraceSubject& subject)
    {
        // A relief is read through a normal map, so a scene with none has none to march.
        return TraceTuple{
            .mSea = subject.mSea,
            .mClass = !subject.mMapped ? StageClass::Plain
                : subject.mRelief      ? StageClass::Relief
                                       : StageClass::Maps,
        };
    }

    std::string TraceTuple::describe(const std::string_view kernel) const
    {
        std::string name(kernel);
        if (mSea)
            name += " sea";
        if (hasMaps())
            name += " maps";
        if (hasRelief())
            name += " relief";
        return name;
    }
}
