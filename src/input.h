#pragma once
/**
 * an input is a hardware data source like a button or whatever
 **/
class Input
{
    public:
        virtual int init() = 0;

        virtual bool changed() = 0;
};

