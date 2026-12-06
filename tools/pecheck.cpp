#include <cstdio>
#include <windows.h>
int main(int argc, char** argv) {
    if (argc < 2) return 2;
    FILE* f = fopen(argv[1], "rb");
    if (!f) return 3;
    IMAGE_DOS_HEADER dos{};
    fread(&dos, sizeof(dos), 1, f);
    fseek(f, dos.e_lfanew, SEEK_SET);
    DWORD sig = 0; fread(&sig, 4, 1, f);
    IMAGE_FILE_HEADER fh{}; fread(&fh, sizeof(fh), 1, f);
    IMAGE_OPTIONAL_HEADER32 oh{}; fread(&oh, sizeof(oh), 1, f);
    printf("subsystem = %u (2=GUI, 3=CONSOLE)\n", oh.Subsystem);
    printf("magic     = 0x%X (10B=PE32, 20B=PE32+)\n", oh.Magic);
    fclose(f);
    return 0;
}
