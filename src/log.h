#pragma once
// logs/latest.log. 줄의 모양과 지난 것을 남기는 방식은 바닐라의 log4j2.xml 과 같다: [시:분:초] [스레드/등급]: 글, 날짜-번호.log.gz
// 콘솔이나 시험 도구가 보고 있어 파일을 열지 않았으면 글만 낸다. 파일을 읽는 사람에게 보이는 글이라 영어로 적는다
#include <filesystem>
#include <string>

namespace mc {

// <folder>/<name>.log 에 적기 시작한다. 다른 창이 쓰고 있으면 <name>-2.log. 적는 동안에도 다른 프로그램이 읽을 수 있다.
// history: 거기 있던 지난번 것을 날짜-번호.log.gz 로 남긴다
bool openLog(const std::filesystem::path& folder, const std::string& name, bool history);
bool logOpened();
void hideFromLog(const std::string& key, const std::string& value);
void logInfo(const char* format, ...);
void logWarn(const char* format, ...);
void logError(const char* format, ...);
void logFile(const char* format, ...);  // 파일을 열었을 때만 (바닐라도 적는 것: 채팅, 접속 ...)

}  // namespace mc
