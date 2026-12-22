#pragma once
#include <mmsystem.h>
#include <dsound.h>
#pragma comment(lib,"dsound.lib")
namespace wuwa_live_dance {
// The add-on worker owns the device and the buffer. No audio calls from pose evaluation.
struct Audio {
    IDirectSound8* device{};
    IDirectSoundBuffer* buffer{};
    std::shared_ptr<const Clip> owner;
    bool playing{};
    void (*report)(const char*){};
    uint64_t nextReport{};
    unsigned corrections{};
    HRESULT lastResult{};
    bool failed(HRESULT hr){
        lastResult=hr;
        return FAILED(hr);
    }
    void error(){
        if(report){
            char line[100];
            sprintf_s(line,"DUET_AUDIO failed hr=0x%08lX",static_cast<unsigned long>(lastResult));
            report(line);
        }
        close();player.sound_error=true;
    }
    void close(){
        if(buffer){buffer->Stop();buffer->Release();buffer=nullptr;}
        if(device){device->Release();device=nullptr;}
        owner.reset();playing=false;nextReport=0;corrections=0;
    }
    bool open(const Clip& clip){
        if(failed(DirectSoundCreate8(nullptr,&device,nullptr))||
           failed(device->SetCooperativeLevel(GetDesktopWindow(),DSSCL_NORMAL)))return false;
        WAVEFORMATEX fmt{WAVE_FORMAT_PCM,2,DWORD(clip.rate),DWORD(clip.rate*4),4,16,0};
        DSBUFFERDESC desc{};
        desc.dwSize=sizeof(desc);desc.lpwfxFormat=&fmt;
        desc.dwFlags=DSBCAPS_GLOBALFOCUS|DSBCAPS_LOCSOFTWARE|DSBCAPS_CTRLVOLUME|DSBCAPS_CTRLFREQUENCY|DSBCAPS_GETCURRENTPOSITION2;
        desc.dwBufferBytes=DWORD(clip.pcm.size());
        if(failed(device->CreateSoundBuffer(&desc,&buffer,nullptr)))return false;
        void* ptr{};DWORD size{};
        if(failed(buffer->Lock(0,desc.dwBufferBytes,&ptr,&size,nullptr,nullptr,0)))return false;
        if(size==desc.dwBufferBytes)std::memcpy(ptr,clip.pcm.data(),size);
        return SUCCEEDED(buffer->Unlock(ptr,size,nullptr,0))&&size==desc.dwBufferBytes;
    }
    void update(){
        auto clip=player.active.load();
        const auto stamp=player.tick.load();
        if(clip!=owner)close();
        const float t=player.time.load()-player.audio_delay.load();
        if(!clip||!clip->has_music||t<0.f||!stamp||GetTickCount64()>stamp+200||player.paused.load()||!player.music.load()||
            t>=float(clip->pcm.size())/(4.f*float(clip->rate))){
            if(playing){buffer->Stop();playing=false;}
            return;
        }
        if(player.sound_error.load())return;
        if(!owner){
            if(!open(*clip)){error();return;}
            owner=clip;
        }
        const LONG volume=LONG(2000.f*std::log10((std::max)(.00001f,player.volume.load())));
        DWORD cursor{},status{};
        const DWORD desired=DWORD(t*float(clip->rate))*4;
        if(failed(buffer->SetVolume(volume))||failed(buffer->SetFrequency(DWORD(float(clip->rate)*player.tempo.load())))||
           failed(buffer->GetCurrentPosition(&cursor,nullptr))||failed(buffer->GetStatus(&status))||
           ((!playing||std::abs(double(cursor)-desired)>clip->rate*.18)&&failed(buffer->SetCurrentPosition(desired)))||
           (!(status&DSBSTATUS_PLAYING)&&failed(buffer->Play(0,0,0)))){
            error();return;
        }
        if(playing&&std::abs(double(cursor)-desired)>clip->rate*.18)++corrections;
        playing=true;
        if(report&&GetTickCount64()>=nextReport){
            nextReport=GetTickCount64()+3000;
            char line[200];
            sprintf_s(line,"DUET_AUDIO t=%.3f cursor=%.3f status=%lu rate=%d volume=%ld corrections=%u",
                double(t),double(cursor)/(4*clip->rate),status,clip->rate,volume,corrections);
            report(line);
        }
    }
};
inline Audio audio;
}
