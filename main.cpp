#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <regex.h>
#include <sys/wait.h>
#include <unistd.h>
#include <limits.h>
#include <sys/stat.h>

#define BUFFER_SIZE 4096
#define MAX_PATTERNS 512

// 전역 변수로 컴파일된 정규식 패턴들을 저장할 배열
regex_t compiled_patterns[MAX_PATTERNS];
char original_patterns[MAX_PATTERNS][BUFFER_SIZE];
int pattern_count = 0;

/**
 * @brief 패턴 파일을 읽어 모든 정규식을 미리 컴파일해서 전역 변수에 저장합니다.
 */
void load_and_compile_patterns(const char *abs_pattern_path) {
    FILE *fp = fopen(abs_pattern_path, "r");
    if (!fp) {
        perror("Fatal: Failed to open pattern file");
        exit(1);
    }

    while (pattern_count < MAX_PATTERNS && fgets(original_patterns[pattern_count], BUFFER_SIZE, fp)) {
        char *pat = original_patterns[pattern_count];
        pat[strcspn(pat, "\n\r")] = 0; // Windows/Linux 줄바꿈 모두 처리

        if (strlen(pat) == 0) continue;

        if (regcomp(&compiled_patterns[pattern_count], pat, REG_EXTENDED | REG_ICASE) != 0) {
            fprintf(stderr, "Could not compile regex: %s\n", pat);
            continue;
        }
        pattern_count++;
    }
    fclose(fp);
    printf("[i] Loaded and compiled %d patterns.\n", pattern_count);
}

/**
 * @brief 미리 컴파일된 정규식들과 텍스트 한 줄을 비교하여 매칭 결과를 출력합니다.
 */
void match_line_with_patterns(char *line, const char *file_path) {
    for (int i = 0; i < pattern_count; i++) {
        if (regexec(&compiled_patterns[i], line, 0, NULL, 0) == 0) {
            line[strcspn(line, "\n\r")] = 0;
            printf("[+] Match in %s: '%s' <- pattern '%s'\n", file_path, line, original_patterns[i]);
        }
    }
}

/**
 * @brief 디렉토리를 재귀적으로 탐색하며 .java 파일을 찾아 분석합니다.
 */
void scan_directory_recursively(const char *dir_path) {
    DIR *dir = opendir(dir_path);
    if (!dir) {
        perror("Warning: Could not open directory to scan");
        return;
    }

    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }

        char full_path[PATH_MAX];
        snprintf(full_path, sizeof(full_path), "%s/%s", dir_path, entry->d_name);

        struct stat path_stat;
        if (stat(full_path, &path_stat) != 0) {
            perror("Warning: Could not stat file");
            continue;
        }

        if (S_ISDIR(path_stat.st_mode)) {
            scan_directory_recursively(full_path); // 재귀 호출
        } else if (strstr(entry->d_name, ".java")) {
            FILE *fp = fopen(full_path, "r");
            if (!fp) {
                perror("Warning: Could not open java file");
                continue;
            }
            char line[BUFFER_SIZE];
            while (fgets(line, sizeof(line), fp)) {
                match_line_with_patterns(line, full_path);
            }
            fclose(fp);
        }
    }
    closedir(dir);
}

int main(int argc, char *argv[]) {
    if (argc != 4) {
        printf("Usage: %s <class_file_or_dir> <output_folder> <pattern_file>\n", argv[0]);
        return 1;
    }

    const char *target_arg = argv[1];
    const char *output_dir_arg = argv[2];
    const char *pattern_file_arg = argv[3];

    // 1. 입력 경로 및 패턴 파일 경로를 절대 경로로 변환
    char abs_target_path[PATH_MAX];
    char abs_pattern_path[PATH_MAX];

    if (realpath(target_arg, abs_target_path) == NULL) {
        perror("Fatal: Failed to resolve absolute path for target");
        return 1;
    }
    if (realpath(pattern_file_arg, abs_pattern_path) == NULL) {
        perror("Fatal: Failed to resolve absolute path for pattern file");
        return 1;
    }

    // 2. 패턴 파일 로드 및 정규식 컴파일
    load_and_compile_patterns(abs_pattern_path);

    // 3. JADX 실행하여 파일 디컴파일
    printf("[i] Running jadx to decompile... Output to: %s\n", output_dir_arg);
    pid_t pid = fork();
    if (pid == 0) { // 자식 프로세스
        execlp("jadx", "jadx", "-d", output_dir_arg, abs_target_path, NULL);
        perror("Fatal: Failed to run jadx");
        exit(1);
    } else { // 부모 프로세스
        int status;
        waitpid(pid, &status, 0);
        if (!(WIFEXITED(status) && WEXITSTATUS(status) == 0)) {
            fprintf(stderr, "Error: jadx process failed.\n");
            return 1;
        }
    }
    printf("[i] Decompilation complete.\n");

    // 4. 디컴파일된 소스코드 스캔 시작
    char scan_root_path[PATH_MAX];
    snprintf(scan_root_path, sizeof(scan_root_path), "%s/sources", output_dir_arg);
    printf("[i] Starting scan in: %s\n", scan_root_path);
    scan_directory_recursively(scan_root_path);

    // 5. 사용된 정규식 메모리 해제 및 분석 완료 메시지
    for (int i = 0; i < pattern_count; i++) {
        regfree(&compiled_patterns[i]);
    }
    printf("\n[i] Analysis complete. Decompiled files are in '%s'.\n", output_dir_arg);

    return 0;
}