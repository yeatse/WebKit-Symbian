// Imports the last part statically, which imports all the others.
extern "C" unsigned DllPartValue6();

int main()
{
    return DllPartValue6() == 7 ? 0 : 1;
}
