#pragma once
#include <Windows.h>
#include "WuWaLivePoseMath.hpp"
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

namespace wuwa_live_pose {

inline std::string encode(const Edit& pose) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<float>::max_digits10);
    out << "{\n  \"version\": 1,\n  \"rotations\": {";
    bool comma=false;
    for (size_t i=0;i<joints;++i) {
        const auto q=pose.rotation[i];
        if (!rotated(q)) continue;
        if (comma) out << ',';
        out << "\n    \"" << names[i] << "\": [" << q.x << ", " << q.y << ", " << q.z << ", " << q.w << ']';
        comma=true;
    }
    if (comma) out << '\n' << "  ";
    out << "},\n  \"pelvis_height_units\": [" << pose.pelvis.x << ", " << pose.pelvis.y << ", " << pose.pelvis.z << "],\n"
        << "  \"hands\": [" << static_cast<int>(pose.hands[0]) << ", " << static_cast<int>(pose.hands[1]) << "]\n}\n";
    return out.str();
}

class PoseJson {
    std::string_view tail_;
    void whitespace() {
        const auto start=tail_.find_first_not_of(" \r\n\t");
        tail_.remove_prefix(start==tail_.npos?tail_.size():start);
    }
    bool take(char ch) {
        whitespace();
        if (tail_.empty()||tail_.front()!=ch) return false;
        tail_.remove_prefix(1);
        return true;
    }
    bool key(std::string_view& name) {
        if (!take('"')) return false;
        const auto end=tail_.find('"');
        if (end==tail_.npos) return false;
        name=tail_.substr(0,end);
        tail_.remove_prefix(end+1);
        return take(':');
    }
    bool integer(int& value) {
        whitespace();
        if (tail_.empty()||tail_.front()<'0'||tail_.front()>'9') return false;
        const auto result=std::from_chars(tail_.data(),tail_.data()+tail_.size(),value);
        if (result.ec!=std::errc{}||(tail_.front()=='0'&&result.ptr-tail_.data()!=1)) return false;
        tail_.remove_prefix(static_cast<size_t>(result.ptr-tail_.data()));
        return true;
    }
    bool number(float& value) {
        whitespace();
        if (tail_.empty()) return false;
        const auto begin=tail_.data(), end=begin+tail_.size();
        auto at=begin;
        if (*at=='-') ++at;
        if (at==end||*at<'0'||*at>'9') return false;
        if (*at++!='0') while (at!=end&&*at>='0'&&*at<='9') ++at;
        if (at!=end&&*at=='.') {
            const auto first=++at;
            while (at!=end&&*at>='0'&&*at<='9') ++at;
            if (at==first) return false;
        }
        if (at!=end&&(*at=='e'||*at=='E')) {
            ++at;
            if (at!=end&&(*at=='+'||*at=='-')) ++at;
            const auto first=at;
            while (at!=end&&*at>='0'&&*at<='9') ++at;
            if (at==first) return false;
        }
        const auto result=std::from_chars(begin,at,value);
        if (result.ec!=std::errc{}||result.ptr!=at||!std::isfinite(value)) return false;
        tail_.remove_prefix(static_cast<size_t>(at-begin));
        return true;
    }
    template <class... Values> bool array(Values&... values) {
        if (!take('[')) return false;
        bool comma=false;
        const auto read=[&](float& v) { if (comma&&!take(',')) return false; comma=true; return number(v); };
        return (read(values)&&...)&&take(']');
    }
    bool rotations(Edit& pose) {
        if (!take('{')) return false;
        if (take('}')) return true;
        uint32_t seen=0;
        do {
            std::string_view name;
            if (!key(name)) return false;
            const auto last=names.begin()+joints;
            const auto found=std::find(names.begin(),last,name);
            if (found==last) return false;
            const auto bone=static_cast<size_t>(found-names.begin());
            if (seen&(1u<<bone)) return false;
            seen|=1u<<bone;
            Q q;
            if (!array(q.x,q.y,q.z,q.w)||norm2(q)<0.99f||norm2(q)>1.01f) return false;
            pose.rotation[bone]=unit(q);
        } while (take(','));
        return take('}');
    }
public:
    explicit PoseJson(std::string_view text):tail_(text) {}
    bool read(Edit& value) {
        if (!take('{')) return false;
        Edit pose;
        uint32_t seen=0;
        do {
            std::string_view field;
            if (!key(field)) return false;
            uint32_t bit=0;
            if (field=="version") {
                int version;
                if (!integer(version)||version!=1) return false;
                bit=1;
            } else if (field=="rotations") {
                if (!rotations(pose)) return false;
                bit=2;
            } else if (field=="pelvis_height_units") {
                if (!array(pose.pelvis.x,pose.pelvis.y,pose.pelvis.z)||length(pose.pelvis)>4.f) return false;
                bit=4;
            } else if (field=="hands") {
                int left,right;
                if (!take('[')||!integer(left)||!take(',')||!integer(right)||!take(']')||
                    left>=static_cast<int>(Hand::count)||right>=static_cast<int>(Hand::count)) return false;
                pose.hands={static_cast<Hand>(left),static_cast<Hand>(right)};
                bit=8;
            } else return false;
            if (seen&bit) return false;
            seen|=bit;
        } while (take(','));
        if (seen!=15||!take('}')) return false;
        whitespace();
        if (!tail_.empty()) return false;
        value=pose;
        return true;
    }
};

class PoseFiles {
    std::filesystem::path directory_,root_,category_;
    std::wstring suffix_=L".json";
    size_t max_file_bytes=32768;

    static bool valid_name(std::wstring_view name) {
        if (name.empty()||name.size()>64||name.front()==L' '||name.back()==L' '||name.back()==L'.') return false;
        for (wchar_t c:name) if (c<32||std::wstring_view(L"<>:\"/\\|?*").find(c)!=name.npos) return false;
        auto device=std::wstring(name.substr(0,name.find(L'.')));
        for (auto& c:device) if (c>=L'a'&&c<=L'z') c-=L'a'-L'A';
        if (device==L"CON"||device==L"PRN"||device==L"AUX"||device==L"NUL"||device==L"CONIN$"||device==L"CONOUT$") return false;
        return !(device.size()==4&&(device.starts_with(L"COM")||device.starts_with(L"LPT"))&&
            std::wstring_view(L"123456789¹²³").find(device.back())!=name.npos);
    }
    std::filesystem::path path(std::wstring_view name) const {
        return valid_name(name)&&!directory_.empty()?directory_/(std::wstring(name)+suffix_):std::filesystem::path{};
    }
    static bool plain_file(const std::filesystem::path& path) {
        const auto attributes=GetFileAttributesW(path.c_str());
        return attributes!=INVALID_FILE_ATTRIBUTES && !(attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));
    }
    static bool plain_directory(const std::filesystem::path& folder) {
        const auto attributes=GetFileAttributesW(folder.c_str());
        return attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_DIRECTORY) && !(attributes&FILE_ATTRIBUTE_REPARSE_POINT);
    }
public:
    void set_directory(const std::filesystem::path& game,std::wstring_view folder=L"WuWaLivePoses",std::wstring_view suffix=L".json") {
        suffix_=suffix;
        max_file_bytes=folder==L"WuWaLiveActions"?1048576:folder==L"WuWaLiveCaptures"?131072:32768;
        directory_=game.empty()?game:game/folder;
        root_.clear();
        if(game.empty()||!folder.starts_with(L"WuWaLive"))return;
        const auto home=game/L"WuWaLive";
        const auto library=home/L"Library";
        category_=folder.substr(8);
        const auto target=library/L"My"/category_;
        std::error_code error;
        for(const auto& parent:{home,library,library/L"My"}){
            std::filesystem::create_directory(parent,error);
            if(error||!plain_directory(parent))return;
        }
        const auto previous=game/L"WuWaLiveLibrary";
        if(plain_directory(previous)&&plain_directory(previous/L"My")&&plain_directory(previous/L"My"/category_))
            directory_=previous/L"My"/category_;
        // Copy the legacy collection once. Never overwrite user saves or move originals.
        const bool first=std::filesystem::create_directory(target,error);
        if(error||!plain_directory(target))return;
        if(first&&plain_directory(directory_)){
            for(const auto& name:list()){
                const auto old=path(name);
                if(std::filesystem::file_size(old,error)<=max_file_bytes&&!error)
                    std::filesystem::copy_file(old,target/old.filename(),std::filesystem::copy_options::skip_existing,error);
                if(error)return;
            }
        }
        root_=library;
        directory_=target;
    }
    const std::filesystem::path& folder() const {return directory_;}
    bool browse(const std::filesystem::path& folder){
        if(!folder.is_absolute()||folder.root_name().wstring().size()!=2||!plain_directory(folder))return false;
        directory_=folder.lexically_normal();
        root_.clear();
        return true;
    }
    bool new_folder(std::wstring_view name){
        if(!valid_name(name)||!plain_directory(directory_))return false;
        const auto child=directory_/name;
        return CreateDirectoryW(child.c_str(),nullptr)&&browse(child);
    }
    static bool directory_ok(const std::filesystem::path& dir){return plain_directory(dir);}
    static bool name_ok(std::wstring_view name){return valid_name(name);}
    static std::wstring timestamp(){
        SYSTEMTIME t{};GetLocalTime(&t);
        wchar_t stamp[40]{};
        swprintf_s(stamp,L"%04d%02d%02d-%02d%02d%02d-%03d",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
        return stamp;
    }
    static std::wstring wide(std::string_view input) {
        if (input.empty()||input.size()>768) return {};
        const int bytes=static_cast<int>(input.size());
        const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,input.data(),bytes,nullptr,0);
        if (!n) return {};
        std::wstring result(static_cast<size_t>(n),L'\0');
        MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,input.data(),bytes,result.data(),n);
        return result;
    }
    static std::string utf8(std::wstring_view input) {
        const int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,input.data(),static_cast<int>(input.size()),nullptr,0,nullptr,nullptr);
        if (!n) return {};
        std::string result(static_cast<size_t>(n),'\0');
        WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,input.data(),static_cast<int>(input.size()),result.data(),n,nullptr,nullptr);
        return result;
    }
    std::vector<std::wstring> list() const {
        std::vector<std::wstring> result;
        auto collect=[&](const std::filesystem::path& dir,const std::wstring& prefix){
            if(!plain_directory(dir))return;
            std::error_code ec;
            for(std::filesystem::directory_iterator it(dir,ec),end;!ec&&it!=end;it.increment(ec)){
                const auto& file=it->path();
                if(_wcsicmp(file.extension().c_str(),suffix_.c_str())||!plain_file(file))continue;
                auto name=file.stem().wstring();
                if(valid_name(name))result.push_back(prefix+name);
            }
        };
        collect(directory_,L"");
        if(!root_.empty()&&plain_directory(root_)){
            std::error_code ec;
            for(std::filesystem::directory_iterator it(root_,ec),end;!ec&&it!=end;it.increment(ec)){
                const auto& dir=it->path();
                auto author=dir.filename().wstring();
                if(_wcsicmp(author.c_str(),L"My")&&valid_name(author)&&plain_directory(dir))
                    collect(dir/category_,author+L"/");
            }
        }
        std::sort(result.begin(),result.end());
        return result;
    }
    bool load(std::wstring_view name,Edit& pose) const {
        std::string text;
        return load_text(name,text)&&PoseJson(text).read(pose);
    }
    bool load_text(std::wstring_view name,std::string& text) const {
        auto file=path(name);
        const auto slash=name.find(L'/');
        if(slash!=name.npos){
            const auto author=name.substr(0,slash),item=name.substr(slash+1);
            if(root_.empty()||!valid_name(author)||!valid_name(item)||!plain_directory(root_))return false;
            const auto dir=root_/author;
            if(!plain_directory(dir))return false;
            file=dir/category_/(std::wstring(item)+suffix_);
        }
        if(file.empty()||!plain_directory(file.parent_path())||!plain_file(file))return false;
        std::ifstream input(file,std::ios::binary);
        std::vector<char> contents(max_file_bytes+1);
        input.read(contents.data(),contents.size());
        const auto bytes=input.gcount();
        if(!input.eof()||bytes<=0||static_cast<size_t>(bytes)>max_file_bytes) return false;
        text.assign(contents.data(),static_cast<size_t>(bytes));
        return true;
    }
    bool save(std::wstring_view name,const Edit& pose) const {
        return save_text(name,encode(pose));
    }
    bool save_text(std::wstring_view name,const std::string& text,bool replace=false) const {
        if(text.empty()||text.size()>max_file_bytes) return false;
        const auto file=path(name);
        if (file.empty()) return false;
        std::error_code error;
        std::filesystem::create_directory(directory_,error);
        if (error||!plain_directory(directory_)) return false;
        if (GetFileAttributesW(file.c_str())!=INVALID_FILE_ATTRIBUTES && (!replace||!plain_file(file))) return false;
        const auto temp=directory_/(L".pose-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".tmp");
        const auto handle=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (handle==INVALID_HANDLE_VALUE) return false;
        const auto count=static_cast<DWORD>(text.size());
        DWORD written=0;
        const bool complete=WriteFile(handle,text.data(),count,&written,nullptr)&&written==count;
        CloseHandle(handle);
        if (complete&&MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_WRITE_THROUGH|(replace?MOVEFILE_REPLACE_EXISTING:0))) return true;
        DeleteFileW(temp.c_str());
        return false;
    }
    bool rename_local(std::wstring_view name,std::wstring_view next) const {
        const auto from=path(name),to=path(next);
        return !from.empty()&&!to.empty()&&plain_directory(directory_)&&plain_file(from)&&MoveFileW(from.c_str(),to.c_str());
    }
    bool remove(std::wstring_view name) const {
        const auto file=path(name);
        return !file.empty()&&plain_directory(directory_)&&plain_file(file)&&DeleteFileW(file.c_str());
    }
};

} // namespace wuwa_live_pose
