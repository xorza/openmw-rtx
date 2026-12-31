#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <iomanip>
#include <limits>

#include <gtest/gtest.h>

#include <components/bullethelpers/operators.hpp>
#include <components/nav/debugdraw/debug.hpp>

namespace NavTesting {
template <class T>
struct Wrapper {
    const T& mValue;
};

template <class Range>
inline testing::Message& writeRange(testing::Message& message, const Range& range, std::size_t newLine) {
    message << "{";
    std::size_t i = 0;
    for (const auto& v : range) {
        if (i++ % newLine == 0) {
            message << "\n";
        }
        message << Wrapper<typename std::decay<decltype(v)>::type>{ v } << ", ";
    }
    return message << "\n}";
}
} // namespace NavTesting

namespace testing {
template <>
inline testing::Message& Message::operator<<(const osg::Vec3f& value) {
    return (*this) << std::setprecision(std::numeric_limits<float>::max_exponent10) << "Vec3fEq(" << value.x() << ", "
                   << value.y() << ", " << value.z() << ')';
}

template <>
inline testing::Message& Message::operator<<(const osg::Vec2i& value) {
    return (*this) << "{" << value.x() << ", " << value.y() << '}';
}

template <>
inline testing::Message& Message::operator<<(const NavTesting::Wrapper<osg::Vec3f>& value) {
    return (*this) << value.mValue;
}

template <>
inline testing::Message& Message::operator<<(const NavTesting::Wrapper<osg::Vec2i>& value) {
    return (*this) << value.mValue;
}

template <>
inline testing::Message& Message::operator<<(const NavTesting::Wrapper<float>& value) {
    return (*this) << std::setprecision(std::numeric_limits<float>::max_exponent10) << value.mValue;
}

template <>
inline testing::Message& Message::operator<<(const NavTesting::Wrapper<std::int32_t>& value) {
    return (*this) << value.mValue;
}

template <>
inline testing::Message& Message::operator<<(const std::deque<osg::Vec3f>& value) {
    return NavTesting::writeRange(*this, value, 1);
}

template <>
inline testing::Message& Message::operator<<(const std::vector<osg::Vec3f>& value) {
    return NavTesting::writeRange(*this, value, 1);
}

template <>
inline testing::Message& Message::operator<<(const std::vector<osg::Vec2i>& value) {
    return NavTesting::writeRange(*this, value, 1);
}

template <>
inline testing::Message& Message::operator<<(const std::vector<float>& value) {
    return NavTesting::writeRange(*this, value, 3);
}

template <>
inline testing::Message& Message::operator<<(const std::vector<std::int32_t>& value) {
    return NavTesting::writeRange(*this, value, 3);
}
} // namespace testing
