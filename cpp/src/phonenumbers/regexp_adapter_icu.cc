// Copyright (C) 2011 The Libphonenumber Authors
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

// Author: George Yakovlev
//         Philippe Liard

// Note that we don't use features of ICU that depend on std::string (e.g.
// UnicodeString::toUTF8String()) to support clients that build ICU without
// -DU_HAVE_STD_STRING.

#include "phonenumbers/regexp_adapter_icu.h"

#include <algorithm>
#include <memory>
#include <stddef.h>
#include <string>
#include <utility>
#include <vector>

#include <unicode/regex.h>
#include <unicode/utf16.h>
#include <unicode/utf8.h>
#include <unicode/stringpiece.h>
#include <unicode/unistr.h>

#include "phonenumbers/base/basictypes.h"
#include "phonenumbers/base/logging.h"
#include "phonenumbers/base/memory/scoped_ptr.h"
#include "phonenumbers/base/synchronization/lock.h"
#include "phonenumbers/default_logger.h"
#include "phonenumbers/string_byte_sink.h"

namespace i18n {
namespace phonenumbers {

using icu::RegexMatcher;
using icu::RegexPattern;
using icu::UnicodeString;

namespace {

// Converts UnicodeString 'source' to a UTF8-formatted std::string.
string UnicodeStringToUtf8String(const UnicodeString& source) {
  string data;
  source.toUTF8String(data);
  return data;
}

// Converts UTF8-formatted std::string 'source' to a UnicodeString.
UnicodeString Utf8StringToUnicodeString(const string& source) {
  // Note that we don't use icu::StringPiece(const string&).
  return UnicodeString::fromUTF8(
      icu::StringPiece(source.c_str(), static_cast<int>(source.size())));
}

}  // namespace

// Implementation of the abstract classes RegExpInput and RegExp using ICU
// regular expression capabilities.

// ICU implementation of the RegExpInput abstract class.
class IcuRegExpInput : public RegExpInput {
 public:
  explicit IcuRegExpInput(const string& utf8_input)
      : utf8_input_(Utf8StringToUnicodeString(utf8_input)),
        position_(0),
        utf8_offsets_initialized_(false) {}

  void EnsureUtf8Offsets() const {
    if (utf8_offsets_initialized_) {
      return;
    }
    utf8_offsets_.resize(utf8_input_.length() + 1);
    int byte_offset = 0;
    for (int32_t utf16_offset = 0; utf16_offset < utf8_input_.length();) {
      const int32_t code_point_start = utf16_offset;
      utf8_offsets_[utf16_offset] = byte_offset;
      UChar32 code_point;
      U16_NEXT(utf8_input_.getBuffer(), utf16_offset, utf8_input_.length(),
               code_point);
      byte_offset += U8_LENGTH(code_point);
      if (utf16_offset - code_point_start == 2) {
        // The midpoint of a surrogate pair is not a valid UTF-8 offset.
        utf8_offsets_[code_point_start + 1] = utf8_offsets_[code_point_start];
      }
      utf8_offsets_[utf16_offset] = byte_offset;
    }
    utf8_offsets_[utf8_input_.length()] = byte_offset;
    utf8_offsets_initialized_ = true;
  }


  // This type is neither copyable nor movable.
  IcuRegExpInput(const IcuRegExpInput&) = delete;
  IcuRegExpInput& operator=(const IcuRegExpInput&) = delete;

  virtual ~IcuRegExpInput() {}

  virtual string ToString() const {
    return UnicodeStringToUtf8String(utf8_input_.tempSubString(position_));
  }

  UnicodeString* Data() {
    return &utf8_input_;
  }

  // The current start position. For a newly created input, position is 0. Each
  // call to ConsumeRegExp() or RegExp::Consume() advances the position in the
  // case of the successful match to be after the match.
  int position() const {
    return position_;
  }

  virtual int GetPosition() const {
    EnsureUtf8Offsets();
    return utf8_offsets_[position_];
  }

  virtual void SetPosition(int byte_offset) {
    EnsureUtf8Offsets();
    const std::vector<int>::const_iterator position =
        std::lower_bound(utf8_offsets_.begin(), utf8_offsets_.end(),
                         byte_offset);
    DCHECK(position != utf8_offsets_.end() && *position == byte_offset);
    position_ = static_cast<int>(position - utf8_offsets_.begin());
  }

  void set_position(int position) {
    DCHECK(position >= 0 && position <= utf8_input_.length());
    position_ = position;
  }

 private:
  UnicodeString utf8_input_;
  int position_;
  mutable std::vector<int> utf8_offsets_;
  mutable bool utf8_offsets_initialized_;

};

// ICU implementation of the RegExp abstract class.
class IcuRegExp : public RegExp {
 public:
  explicit IcuRegExp(const string& utf8_regexp) {
    UParseError parse_error;
    UErrorCode status = U_ZERO_ERROR;
    utf8_regexp_.reset(RegexPattern::compile(
        Utf8StringToUnicodeString(utf8_regexp), 0, parse_error, status));
    if (U_FAILURE(status)) {
      // The provided regular expressions should compile correctly.
      LOG(ERROR) << "Error compiling regular expression: " << utf8_regexp;
      utf8_regexp_.reset(NULL);
    }
  }

  // This type is neither copyable nor movable.
  IcuRegExp(const IcuRegExp&) = delete;
  IcuRegExp& operator=(const IcuRegExp&) = delete; 

  virtual ~IcuRegExp() {}

  virtual bool IsValid() const {
    return utf8_regexp_.get() != NULL;
  }

  virtual bool Consume(RegExpInput* input_string,
                       bool anchor_at_start,
                       string* matched_string1,
                       string* matched_string2,
                       string* matched_string3,
                       string* matched_string4,
                       string* matched_string5,
                       string* matched_string6) const {
    DCHECK(input_string);
    if (!utf8_regexp_.get()) {
      return false;
    }
    IcuRegExpInput* const input = static_cast<IcuRegExpInput*>(input_string);
    UErrorCode status = U_ZERO_ERROR;
    MatcherLease matcher(*this, *input->Data(), status);
    bool match_succeeded = anchor_at_start
        ? matcher->lookingAt(input->position(), status)
        : matcher->find(input->position(), status);
    if (!match_succeeded || U_FAILURE(status)) {
      return false;
    }
    string* const matched_strings[] = {matched_string1, matched_string2,
                                       matched_string3, matched_string4,
                                       matched_string5, matched_string6};
    // If less matches than expected - fail.
    for (size_t i = 0; i < arraysize(matched_strings); ++i) {
      if (matched_strings[i]) {
        // Groups are counted from 1 rather than 0.
        const int group_index = static_cast<int>(i + 1);
        if (group_index > matcher->groupCount()) {
          return false;
        }
        *matched_strings[i] =
            UnicodeStringToUtf8String(matcher->group(group_index, status));
      }
    }
    input->set_position(matcher->end(status));
    return !U_FAILURE(status);
  }

  virtual bool FindAndConsumeWholeMatch(RegExpInput* input_string,
                                        string* matched_string) const {
    DCHECK(input_string);
    DCHECK(matched_string);
    if (!utf8_regexp_.get()) {
      return false;
    }
    IcuRegExpInput* const input = static_cast<IcuRegExpInput*>(input_string);
    UErrorCode status = U_ZERO_ERROR;
    MatcherLease matcher(*this, *input->Data(), status);
    if (!matcher->find(input->position(), status) || U_FAILURE(status)) {
      return false;
    }
    *matched_string = UnicodeStringToUtf8String(matcher->group(status));
    input->set_position(matcher->end(status));
    return !U_FAILURE(status);
  }

  bool Match(const string& input_string,
             bool full_match,
             string* matched_string) const {
    if (!utf8_regexp_.get()) {
      return false;
    }
    IcuRegExpInput input(input_string);
    UErrorCode status = U_ZERO_ERROR;
    MatcherLease matcher(*this, *input.Data(), status);
    bool match_succeeded = full_match
        ? matcher->matches(input.position(), status)
        : matcher->find(input.position(), status);
    if (!match_succeeded || U_FAILURE(status)) {
      return false;
    }
    if (matcher->groupCount() > 0 && matched_string) {
      *matched_string = UnicodeStringToUtf8String(matcher->group(1, status));
    }
    return !U_FAILURE(status);
  }

  bool Replace(string* string_to_process,
               bool global,
               const string& replacement_string) const {
    DCHECK(string_to_process);
    if (!utf8_regexp_.get()) {
      return false;
    }
    IcuRegExpInput input(*string_to_process);
    UErrorCode status = U_ZERO_ERROR;
    MatcherLease matcher(*this, *input.Data(), status);
    if (U_FAILURE(status)) {
      return false;
    }

    UnicodeString output;
    // We reimplement ReplaceFirst and ReplaceAll such that their behaviour is
    // consistent with the RE2 reg-ex matcher.
    if (!matcher->find()) {
      return false;
    }
    matcher->appendReplacement(output,
                               Utf8StringToUnicodeString(replacement_string),
                               status);
    if (global) {
      // Continue and look for more matches.
      while (matcher->find()) {
        matcher->appendReplacement(
            output,
            Utf8StringToUnicodeString(replacement_string),
            status);
      }
    }

    matcher->appendTail(output);
    if (U_FAILURE(status)) {
      return false;
    }
    const string replaced_string = UnicodeStringToUtf8String(output);
    *string_to_process = replaced_string;
    return true;
  }

 private:
  // Constructing and destroying a RegexMatcher costs more than matching a
  // short input, so one matcher is cached for reuse. RegexMatcher is not
  // thread-safe, but this object may be shared between threads. The cache
  // therefore holds at most one idle matcher, and a caller owns a matcher
  // exclusively from taking it out of the cache until giving it back. A caller
  // that finds the cache empty (concurrent or re-entrant use) creates its own
  // matcher, and a surplus matcher is deleted when given back. The lock only
  // guards the hand-off; matching happens outside it.
  class MatcherLease {
   public:
    // Leases a matcher reset to 'input', which must outlive the lease.
    MatcherLease(const IcuRegExp& regexp, const UnicodeString& input,
                 UErrorCode& status)
        : regexp_(regexp) {
      {
        AutoLock l(regexp_.matcher_lock_);
        matcher_ = std::move(regexp_.idle_matcher_);
      }
      if (!matcher_) {
        matcher_.reset(regexp_.utf8_regexp_->matcher(status));
      }
      if (matcher_) {
        matcher_->reset(input);
      }
    }

    // This type is neither copyable nor movable.
    MatcherLease(const MatcherLease&) = delete;
    MatcherLease& operator=(const MatcherLease&) = delete;

    ~MatcherLease() {
      if (!matcher_) {
        return;
      }
      // Do not leave the cached matcher pointing at the caller's input.
      matcher_->reset(regexp_.empty_input_);
      AutoLock l(regexp_.matcher_lock_);
      if (!regexp_.idle_matcher_) {
        regexp_.idle_matcher_ = std::move(matcher_);
      }
    }

    RegexMatcher* operator->() const {
      return matcher_.get();
    }

   private:
    const IcuRegExp& regexp_;
    std::unique_ptr<RegexMatcher> matcher_;
  };

  // The matcher refers to the pattern and to empty_input_, so it is declared
  // after them to be destroyed first.
  scoped_ptr<RegexPattern> utf8_regexp_;
  const UnicodeString empty_input_;
  mutable Lock matcher_lock_;
  // Guarded by matcher_lock_.
  mutable std::unique_ptr<RegexMatcher> idle_matcher_;
};

RegExpInput* ICURegExpFactory::CreateInput(const string& utf8_input) const {
  return new IcuRegExpInput(utf8_input);
}

RegExp* ICURegExpFactory::CreateRegExp(const string& utf8_regexp) const {
  return new IcuRegExp(utf8_regexp);
}

}  // namespace phonenumbers
}  // namespace i18n
