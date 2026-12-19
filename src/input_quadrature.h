#pragma once

#include <QuadratureDecoder.h>
#include "input.h"

class InputQuadrature : public Input
{
protected:
    QuadratureDecoder decoder;
    const uint pinBase;
    int32_t index;
    int32_t last;

public:
    InputQuadrature(const uint pinBase)
        : pinBase(pinBase),
        last(0)
    {
    }

    int init();

    bool changed();
};
