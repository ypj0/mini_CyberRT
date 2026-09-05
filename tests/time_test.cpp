#include "time/duration.h"
#include "time/rate.h"
#include "time/time.h"

#include <gtest/gtest.h>

#include <sstream>
#include <string>

namespace cyber {
namespace time {
namespace {

TEST(DurationTest, ConstructsAndConvertsUnits) {
  EXPECT_EQ(Duration(1500000000).ToSecond(), 1.5);
  EXPECT_EQ(Duration(1500000000).ToNanosecond(), 1500000000);
  EXPECT_EQ(Duration(1, 500000000).ToNanosecond(), 1500000000);
  EXPECT_TRUE(Duration().IsZero());
  EXPECT_FALSE(Duration(1).IsZero());
}

TEST(DurationTest, SupportsSignedArithmeticAndComparison) {
  const Duration first(2, 0);
  const Duration second(1, 500000000);

  EXPECT_EQ((first - second).ToNanosecond(), 500000000);
  EXPECT_EQ((first + second).ToNanosecond(), 3500000000);
  EXPECT_EQ((second * 2.0).ToNanosecond(), 3000000000);
  EXPECT_EQ((-second).ToNanosecond(), -1500000000);

  EXPECT_TRUE(first > second);
  EXPECT_TRUE(second < first);
  EXPECT_TRUE(first != second);
}

TEST(TimeTest, ConvertsBetweenSecondsMicrosecondsAndNanoseconds) {
  const Time value(1500000000);

  EXPECT_EQ(value.ToSecond(), 1.5);
  EXPECT_EQ(value.ToMicrosecond(), 1500000);
  EXPECT_EQ(value.ToNanosecond(), 1500000000);
  EXPECT_FALSE(value.IsZero());
  EXPECT_TRUE(Time().IsZero());
}

TEST(TimeTest, SupportsDurationArithmetic) {
  const Time start(2, 0);
  const Time later(3, 500000000);

  EXPECT_EQ((later - start).ToNanosecond(), 1500000000);
  EXPECT_EQ((start + Duration(1, 500000000)).ToNanosecond(),
            3500000000);
  EXPECT_EQ((later - Duration(1, 500000000)).ToNanosecond(),
            2000000000);
  EXPECT_TRUE(later > start);
}

TEST(TimeTest, FormatsAndStreamsTime) {
  const Time value(1500000000);
  const std::string text = value.ToString();
  EXPECT_NE(text.find('.'), std::string::npos);

  std::ostringstream stream;
  stream << value;
  EXPECT_EQ(stream.str(), text);
}

TEST(TimeTest, NowAndMonoTimeProduceNonZeroValues) {
  EXPECT_FALSE(Time::Now().IsZero());
  EXPECT_FALSE(Time::MonoTime().IsZero());
  EXPECT_TRUE(Time::MAX > Time::MIN);
}

TEST(RateTest, ComputesExpectedCycleTime) {
  const Rate by_frequency(10.0);
  EXPECT_EQ(by_frequency.ExpectedCycleTime().ToNanosecond(), 100000000);
  EXPECT_TRUE(by_frequency.CycleTime().IsZero());

  const Rate by_nanoseconds(static_cast<uint64_t>(200000000));
  EXPECT_EQ(by_nanoseconds.ExpectedCycleTime().ToNanosecond(), 200000000);

  const Rate by_duration(Duration(250000000));
  EXPECT_EQ(by_duration.ExpectedCycleTime().ToNanosecond(), 250000000);
}

}  // namespace
}  // namespace time
}  // namespace cyber
