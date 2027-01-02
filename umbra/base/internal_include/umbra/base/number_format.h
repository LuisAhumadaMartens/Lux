#ifndef UMBRA_BASE_NUMBER_FORMAT_H_
#define UMBRA_BASE_NUMBER_FORMAT_H_

#include <string>

namespace umbra::base {

[[nodiscard]] std::string FormatShortest(double value);

[[nodiscard]] std::string FormatScientific(double value);

[[nodiscard]] std::string FormatSignificant(double value, int precision);

}

#endif
