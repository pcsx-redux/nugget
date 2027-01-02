/*

MIT License

Copyright (c) 2026 PCSX-Redux authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

*/

#include <stdint.h>

#include "common/util/bitfield.hh"
#include "snitch_all.hpp"

using Utilities::BitField;
using Utilities::BitSpan;

namespace {

struct Flag : BitSpan<bool> {};
struct Delta : BitSpan<int32_t, 6> {};
struct Small : BitSpan<int8_t, 5> {};
struct Count : BitSpan<uint32_t, 20> {};
struct Byte : BitSpan<int32_t, 8> {};
struct Tail : BitSpan<int16_t, 16> {};
typedef BitField<Flag, Delta, Small, Count, Byte, Tail> Fields;

enum class Mode { First, Last = 7 };
struct ModeField : BitSpan<Mode, 3> {};

struct Word : BitSpan<uint32_t> {};
struct SignedWord : BitSpan<int32_t> {};
typedef BitField<Word, SignedWord> Words;

}  // namespace

TEST_CASE("BitField gives back negative numbers") {
    alignas(4) Fields fields;
    fields.clear();
    fields.set<Delta>(-3);
    REQUIRE(fields.get<Delta>() == -3);
    fields.set<Small>(-16);
    fields.set<Byte>(-100);
    fields.set<Tail>(-30000);
    REQUIRE(fields.get<Small>() == -16);
    REQUIRE(fields.get<Byte>() == -100);
    REQUIRE(fields.get<Tail>() == -30000);
    // The neighbors are as they were.
    REQUIRE(fields.get<Delta>() == -3);
    REQUIRE(fields.get<Flag>() == false);
    REQUIRE(fields.get<Count>() == 0);
}

TEST_CASE("BitField keeps positive numbers") {
    alignas(4) Fields fields;
    fields.clear();
    fields.set<Flag>(true);
    fields.set<Delta>(31);
    fields.set<Small>(15);
    fields.set<Count>(0xfffff);
    fields.set<Byte>(127);
    REQUIRE(fields.get<Flag>() == true);
    REQUIRE(fields.get<Delta>() == 31);
    REQUIRE(fields.get<Small>() == 15);
    REQUIRE(fields.get<Count>() == 0xfffff);
    REQUIRE(fields.get<Byte>() == 127);
}

TEST_CASE("BitField with elements of 32 bits") {
    alignas(4) Words words;
    words.set<Word>(0xfedcba98);
    words.set<SignedWord>(-2);
    REQUIRE(words.get<Word>() == 0xfedcba98);
    REQUIRE(words.get<SignedWord>() == -2);
}

TEST_CASE("BitField with whole elements at odd addresses") {
    struct First : BitSpan<uint8_t> {};
    struct Half : BitSpan<uint16_t> {};
    struct Second : BitSpan<uint16_t> {};
    struct Long : BitSpan<uint32_t> {};
    alignas(4) BitField<First, Half, Second, Long> fields;
    fields.clear();
    fields.set<Half>(0x1234);
    fields.set<Long>(0x89abcdef);
    fields.set<Second>(0x5678);
    fields.set<First>(0x9a);
    REQUIRE(fields.get<First>() == 0x9a);
    REQUIRE(fields.get<Half>() == 0x1234);
    REQUIRE(fields.get<Second>() == 0x5678);
    REQUIRE(fields.get<Long>() == 0x89abcdef);
}

TEST_CASE("BitField takes an enum as positive") {
    BitField<ModeField> field;
    field.clear();
    field.set<ModeField>(Mode::Last);
    REQUIRE((field.get<ModeField>() == Mode::Last));
}
