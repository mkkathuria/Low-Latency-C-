#include <iostream>
#include <any>
struct Value
{
    enum type
    {
        INT,
        MAP
    } type;
};
int main()
{
    std::any x;
    Value::INT
}