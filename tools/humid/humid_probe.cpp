// Prints what sim/core/humid_tables.hpp returns, so tools/humid/test_humid_tables.py can compare
// the real lookup code with PsychroLib. Not part of the simulation and not linked into it.
//
// Output, one line each: "P <temp> <pressure> <density> <ratio>" for temperatures from 1 degree below the
// table to 1 degree above it in steps of 1/64 degree C. Then, for every vapour pressure read from
// standard input (one raw integer per line, in hPa), "D <vapour pressure> <dew point>". All values are raw
// 16.16 integers.

#include "core/humid_tables.hpp"

#include <cstdio>
#include <iostream>

int main()
{
    using namespace sim::humid;
    for (int t = kTempMin - 65536; t <= kTempMax + 65536; t += 1024)
        std::printf("P %d %d %d %d\n", t, satVapourPressure(t), satVapourDensity(t),
                    satHumidityRatio(t));
    int p = 0;
    while (std::cin >> p)
        std::printf("D %d %d\n", p, dewPoint(p));
    return 0;
}
