// Copyright (C) 2026 The Libphonenumber Authors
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

// Checks that every regular expression in the compiled-in metadata compiles
// with the regexp engine the library is built with. The engines accept
// different syntax, so a pattern that only one of them rejects would otherwise
// fail silently at run time. This file is built into libphonenumber_test, where
// it covers the test metadata, and into production_metadata_regexp_test, where
// it covers the production metadata.

#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "phonenumbers/base/memory/scoped_ptr.h"
#include "phonenumbers/metadata.h"
#include "phonenumbers/phonemetadata.pb.h"
#include "phonenumbers/phonenumberutil.h"
#include "phonenumbers/regexp_factory.h"
#include "phonenumbers/short_metadata.h"
#include "phonenumbers/stringutil.h"

// The alternate formats are only built with the ICU regexp engine.
#if defined(I18N_PHONENUMBERS_USE_ALTERNATE_FORMATS) && \
    defined(I18N_PHONENUMBERS_USE_ICU_REGEXP)
#include "phonenumbers/alternate_format.h"
#endif  // I18N_PHONENUMBERS_USE_ALTERNATE_FORMATS && USE_ICU_REGEXP

namespace i18n {
namespace phonenumbers {

namespace {

// A regular expression and where it comes from, to identify it in a failure.
typedef std::pair<string, string> LabeledPattern;

void AddPattern(const string& source, const string& pattern,
                std::vector<LabeledPattern>* patterns) {
  patterns->push_back(LabeledPattern(source, pattern));
}

void AddDescPattern(const string& source, const PhoneNumberDesc& desc,
                    std::vector<LabeledPattern>* patterns) {
  if (desc.has_national_number_pattern()) {
    AddPattern(StrCat(source, " national_number_pattern"),
               desc.national_number_pattern(), patterns);
  }
}

void AddFormatPatterns(const string& source,
                       const google::protobuf::RepeatedPtrField<NumberFormat>&
                           formats,
                       std::vector<LabeledPattern>* patterns) {
  for (int i = 0; i < formats.size(); ++i) {
    AddPattern(StrCat(source, " pattern"), formats.Get(i).pattern(), patterns);
    for (int j = 0; j < formats.Get(i).leading_digits_pattern_size(); ++j) {
      AddPattern(StrCat(source, " leading_digits_pattern"),
                 formats.Get(i).leading_digits_pattern(j), patterns);
    }
  }
}

void AddMetadataPatterns(const PhoneMetadata& metadata,
                         std::vector<LabeledPattern>* patterns) {
  const string id = StrCat(metadata.id(), " (", metadata.country_code(), ")");
  const PhoneNumberDesc* const descs[] = {
      &metadata.general_desc(), &metadata.fixed_line(), &metadata.mobile(),
      &metadata.toll_free(), &metadata.premium_rate(), &metadata.shared_cost(),
      &metadata.personal_number(), &metadata.voip(), &metadata.pager(),
      &metadata.uan(), &metadata.emergency(), &metadata.voicemail(),
      &metadata.short_code(), &metadata.standard_rate(),
      &metadata.carrier_specific(), &metadata.sms_services(),
      &metadata.no_international_dialling()};
  for (size_t i = 0; i < sizeof(descs) / sizeof(descs[0]); ++i) {
    AddDescPattern(id, *descs[i], patterns);
  }
  if (metadata.has_international_prefix()) {
    AddPattern(StrCat(id, " international_prefix"),
               metadata.international_prefix(), patterns);
  }
  if (metadata.has_national_prefix_for_parsing()) {
    AddPattern(StrCat(id, " national_prefix_for_parsing"),
               metadata.national_prefix_for_parsing(), patterns);
  }
  if (metadata.has_leading_digits()) {
    AddPattern(StrCat(id, " leading_digits"), metadata.leading_digits(),
               patterns);
  }
  AddFormatPatterns(StrCat(id, " number_format"), metadata.number_format(),
                    patterns);
  AddFormatPatterns(StrCat(id, " intl_number_format"),
                    metadata.intl_number_format(), patterns);
}

void ExpectAllPatternsCompile(const MetadataBytes& bytes) {
  PhoneMetadataCollection collection;
  ASSERT_TRUE(collection.ParseFromArray(bytes.data(), bytes.size()));
  ASSERT_GT(collection.metadata_size(), 0);

  std::vector<LabeledPattern> patterns;
  for (int i = 0; i < collection.metadata_size(); ++i) {
    AddMetadataPatterns(collection.metadata(i), &patterns);
  }
  ASSERT_FALSE(patterns.empty());

  const RegExpFactory factory;
  for (size_t i = 0; i < patterns.size(); ++i) {
    const scoped_ptr<const RegExp> regexp(
        factory.CreateRegExp(patterns[i].second));
    EXPECT_TRUE(regexp->IsValid())
        << "Cannot compile " << patterns[i].first << ": " << patterns[i].second;
  }
}

}  // namespace

class MetadataRegExpTest : public testing::Test {
 protected:
  MetadataRegExpTest() {
    // A pattern that fails to compile is logged, which needs the logger that
    // PhoneNumberUtil installs when it is first created.
    PhoneNumberUtil::GetInstance();
  }
};

TEST_F(MetadataRegExpTest, MetadataPatternsCompile) {
  ExpectAllPatternsCompile(GetMetadata());
}

TEST_F(MetadataRegExpTest, ShortNumberMetadataPatternsCompile) {
  ExpectAllPatternsCompile(GetShortMetadata());
}

// The alternate formats are only built with the ICU regexp engine.
#if defined(I18N_PHONENUMBERS_USE_ALTERNATE_FORMATS) && \
    defined(I18N_PHONENUMBERS_USE_ICU_REGEXP)
TEST_F(MetadataRegExpTest, AlternateFormatPatternsCompile) {
  ExpectAllPatternsCompile(GetAlternateFormat());
}
#endif  // I18N_PHONENUMBERS_USE_ALTERNATE_FORMATS && USE_ICU_REGEXP

}  // namespace phonenumbers
}  // namespace i18n
