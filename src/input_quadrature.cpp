#include "input_quadrature.h"

#include <stdio.h>


int InputQuadrature::init()
{
    decoder.init(pio0);
    index = decoder.addQuadratureEncoder(pinBase);
    return 0;
}

bool InputQuadrature::changed()
{

    int32_t cur = decoder.getCount(index);
    int32_t delta = cur - last;
    last = cur;
    return delta != 0;
}
