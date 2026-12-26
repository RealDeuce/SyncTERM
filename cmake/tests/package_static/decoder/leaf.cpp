// SPDX-License-Identifier: BSD-2-Clause
#include <string>

extern "C" int
leaf(void)
{
	return static_cast<int>(std::string(40, 'x').size());
}
