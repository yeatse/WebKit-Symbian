// An executable that imports one padded DLL statically.
extern "C" unsigned DllProbeValue();

int main()
{
    return DllProbeValue() == (0x600d600du ^ 0x0e0d0e0du) ? 0 : 1;
}
