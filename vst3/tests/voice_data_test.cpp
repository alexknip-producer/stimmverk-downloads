// SPDX-License-Identifier: GPL-3.0-only
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "Sc01Decode.h"
#include "VoiceEngine.h"
#include <array>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <string>

int main()
{
    // Reversed synthetic address order. Vary one wire at a time.
    std::array<uint8_t,512> data{};
    for (int i=0; i<64; ++i) data[8*i+7]=63-i;
    data[8]=1;
    data[16+1]=1<<2;
    data[24+4]=1<<4;
    sc01_phone rows[64]{};
    decodeSc01(data.data(),rows);
    assert(rows[62].f1==8 && rows[62].va==0);
    assert(rows[61].fc==4 && rows[60].closure==1);
    assert(rows[63].duration==127 && rows[63].f1==0);
    assert(jv_import_voice_data(JV_VTRX_OFF,"",0));
    auto file=std::filesystem::current_path()/"synthetic-voice-data-test.bin";
    for (auto size : {0,511,512,513,2048,2049}) {
        std::ofstream stream(file,std::ios::binary);
        std::string wrong(size,'x');
        stream.write(wrong.data(),wrong.size());
        stream.close();
        for (int model : {JV_VTRX_SV01,JV_VTRX_SV02}) {
            assert(jv_import_voice_data(model,file.u8string().c_str(),0));
            assert(!jv_voice_available(model));
        }
    }
    std::filesystem::remove(file);
    assert(jv_voice_available(JV_VTRX_OFF));
    assert(jv_voice_available(JV_VTRX_VT06));
    assert(jv_voice_available(JV_VTRX_VT06HF));
}
