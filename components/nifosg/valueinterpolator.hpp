#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <type_traits>

#include <osg/Quat>
#include <osg/Vec3f>
#include <osg/Vec4f>

#include <components/nif/nifkey.hpp>
#include <components/resource/heldbytes.hpp>

namespace NifOsg {
namespace Impl {
// Unlike OSG's slerp, NetImmerse's does not take the shortest path
inline osg::Quat quatSlerp(double t, const osg::Quat& from, const osg::Quat& to) {
    using Scalar = osg::Quat::value_type;
    const double angle = std::acos(std::clamp(from.asVec4() * to.asVec4(), -1.0, 1.0));
    const double sine = std::sin(angle);
    // It also falls back to 'from' for small angles instead of lerp
    if (sine < 0.001) {
        return from;
    }
    const Scalar scaleFrom(std::sin((1.0 - t) * angle) / sine);
    const Scalar scaleTo(std::sin(t * angle) / sine);
    return from * scaleFrom + to * scaleTo;
}
} // namespace Impl

// interpolation of keyframes
template <typename MapT>
class ValueInterpolator {
    typename MapT::MapType::const_iterator retrieveKey(float time) const {
        // retrieve the current position in the map, optimized for the most common case
        // where time moves linearly along the keyframe track
        if (mLastHighKey != mKeys->mKeys.end()) {
            if (time > mLastHighKey->first) {
                // try if we're there by incrementing one
                ++mLastLowKey;
                ++mLastHighKey;
            }
            if (mLastHighKey != mKeys->mKeys.end() && time >= mLastLowKey->first && time <= mLastHighKey->first) {
                return mLastHighKey;
            }
        }

        return std::lower_bound(
            mKeys->mKeys.begin(), mKeys->mKeys.end(), time,
            [](const typename MapT::MapType::value_type& key, float t) { return key.first < t; }
        );
    }

public:
    using ValueT = typename MapT::ValueType;

    ValueInterpolator() = default;

    template <class T>
    // An interpolator converts from the NIF data it reads.
    // NOLINTNEXTLINE(google-explicit-constructor)
    ValueInterpolator(const T* interpolator)
        requires(std::conjunction_v<
            std::disjunction<
                std::is_same<ValueT, float>,
                std::is_same<ValueT, osg::Vec3f>,
                std::is_same<ValueT, bool>,
                std::is_same<ValueT, osg::Vec4f>>,
            std::is_same<decltype(T::mDefaultValue), ValueT>>)
        : mDefaultVal(interpolator->mDefaultValue) {
        if (interpolator->mData.empty()) {
            return;
        }
        mKeys = interpolator->mData->mKeyList;
        if (mKeys) {
            mLastLowKey = mKeys->mKeys.end();
            mLastHighKey = mKeys->mKeys.end();
        }
    }

    // NOLINTNEXTLINE(google-explicit-constructor)
    ValueInterpolator(const std::shared_ptr<const MapT>& keys, const ValueT& defaultVal = ValueT())
        : mKeys(keys)
        , mDefaultVal(defaultVal) {
        if (keys) {
            mLastLowKey = mKeys->mKeys.end();
            mLastHighKey = mKeys->mKeys.end();
        }
    }

    /// The heap its key list takes, at the list's capacity, where `seen` meets the list for the first time.
    std::uint64_t getKeyBytes(Resource::SeenBlocks& seen) const {
        if (!seen.meets(mKeys.get())) {
            return 0;
        }
        return sizeof(MapT) + std::uint64_t{ mKeys->mKeys.capacity() } * sizeof(typename MapT::MapType::value_type);
    }

    ValueT interpKey(float time) const {
        if (empty()) {
            return mDefaultVal;
        }

        const typename MapT::MapType& keys = mKeys->mKeys;

        if (time <= keys.front().first) {
            return keys.front().second.mValue;
        }
        if (time >= keys.back().first) {
            return keys.back().second.mValue;
        }

        auto it = retrieveKey(time);

        // now do the actual interpolation
        if (it != keys.end()) {
            // cache for next time
            mLastHighKey = it;
            mLastLowKey = --it;

            const float highTime = mLastHighKey->first;
            const float lowTime = mLastLowKey->first;
            if (highTime == lowTime) {
                return mLastLowKey->second.mValue;
            }

            const float a = (time - lowTime) / (highTime - lowTime);

            return interpolate(mLastLowKey->second, mLastHighKey->second, a, mKeys->mInterpolationType);
        }

        return keys.back().second.mValue;
    }

    bool empty() const { return !mKeys || mKeys->mKeys.empty(); }

private:
    template <typename ValueType>
    ValueType interpolate(
        const Nif::KeyT<ValueType>& a,
        const Nif::KeyT<ValueType>& b,
        float fraction,
        std::uint32_t type
    ) const {
        switch (type) {
            case Nif::InterpolationType_Constant:
                return fraction > 0.5f ? b.mValue : a.mValue;
            case Nif::InterpolationType_Quadratic:
            case Nif::InterpolationType_TCB: {
                // Using a cubic Hermite spline.
                // b1(t) = 2t^3  - 3t^2 + 1
                // b2(t) = -2t^3 + 3t^2
                // b3(t) = t^3 - 2t^2 + t
                // b4(t) = t^3 - t^2
                // f(t) = a.mValue * b1(t) + b.mValue * b2(t) + a.mOutTan * b3(t) + b.mInTan * b4(t)
                const float t = fraction;
                const float t2 = t * t;
                const float t3 = t2 * t;
                const float b1 = 2.f * t3 - 3.f * t2 + 1;
                const float b2 = -2.f * t3 + 3.f * t2;
                const float b3 = t3 - 2.f * t2 + t;
                const float b4 = t3 - t2;
                return static_cast<ValueType>(a.mValue * b1 + b.mValue * b2 + a.mOutTan * b3 + b.mInTan * b4);
            }
            default:
                return static_cast<ValueType>(a.mValue + ((b.mValue - a.mValue) * fraction));
        }
    }

    osg::Quat interpolate(
        const Nif::KeyT<osg::Quat>& a,
        const Nif::KeyT<osg::Quat>& b,
        float fraction,
        std::uint32_t type
    ) const {
        switch (type) {
            case Nif::InterpolationType_Constant:
                return fraction > 0.5f ? b.mValue : a.mValue;
            case Nif::InterpolationType_Quadratic:
            case Nif::InterpolationType_TCB: {
                const osg::Quat from = Impl::quatSlerp(fraction, a.mValue, b.mValue);
                const osg::Quat to = Impl::quatSlerp(fraction, a.mOutTan, b.mInTan);
                return Impl::quatSlerp(2.0 * fraction * (1.0 - fraction), from, to);
            }
            default: {
                // FIXME: This should probably use quatSlerp
                // but quaternions aren't currently hemisphere-aligned for linear
                // and it makes little difference either way
                osg::Quat result;
                result.slerp(fraction, a.mValue, b.mValue);
                return result;
            }
        }
    }

    mutable typename MapT::MapType::const_iterator mLastLowKey;
    mutable typename MapT::MapType::const_iterator mLastHighKey;

    std::shared_ptr<const MapT> mKeys;

    ValueT mDefaultVal = ValueT();
};

using QuaternionInterpolator = ValueInterpolator<Nif::QuaternionKeyMap>;
using FloatInterpolator = ValueInterpolator<Nif::FloatKeyMap>;
using Vec3Interpolator = ValueInterpolator<Nif::Vector3KeyMap>;
using Vec4Interpolator = ValueInterpolator<Nif::Vector4KeyMap>;
using BoolInterpolator = ValueInterpolator<Nif::BoolKeyMap>;
} // namespace NifOsg
