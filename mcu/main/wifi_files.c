#include "wifi_files.h"
#include "lynx_step.h"
#include "core_switch.h"
#include "link_port.h"
#include "wifi_link.h"
#define LYNX_HEAP(Tag) LYNX_STEP("%s heap=%u min=%u largest=%u", Tag, (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT), \
    (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT))
#include "wifi_files_ui.h"
#include "wifi_file_store.h"
#include "wifi_network.h"
#include "esp_rom_crc.h"
#include "esp_heap_caps.h"
#include <ctype.h>
#include "pc_backup.h"
#include "cart_backup.h"
#include "cart_store.h"
#include "diag_log.h"
#include "sd_card.h"
#include "sd_list.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_http_server.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "cJSON.h"
#include "esp_console.h"
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Off at boot. One HTTP task owns all file handles; one control task owns the
 * SD mount and PC-mode mutex. Stop drains HTTP before unmounting/releasing. */
static portMUX_TYPE Lock = portMUX_INITIALIZER_UNLOCKED;
static WifiFilesStatus Status;
static bool StopRequested;
static int64_t LastActivity;
static char Token[33];
static httpd_handle_t Server;

static unsigned PairFailures;
static int64_t PairBlockedUntil;
extern const unsigned char PageStart[] asm("_binary_wifi_files_html_start");
extern const unsigned char PageEnd[] asm("_binary_wifi_files_html_end");

static void Snapshot(WifiFilesStatus *Out)
{
    portENTER_CRITICAL(&Lock); *Out = Status; portEXIT_CRITICAL(&Lock);
    WifiNetwork_GetStatus(&Out->Network);
}
static void Message(const char *Text)
{
    portENTER_CRITICAL(&Lock);
    snprintf(Status.Message, sizeof(Status.Message), "%s", Text);
    portEXIT_CRITICAL(&Lock);
}
static bool Stopping(void)
{
    portENTER_CRITICAL(&Lock); bool Stop = StopRequested; portEXIT_CRITICAL(&Lock);
    return Stop;
}
static void Touch(void)
{
    portENTER_CRITICAL(&Lock); LastActivity = esp_timer_get_time(); portEXIT_CRITICAL(&Lock);
}
static esp_err_t Json(httpd_req_t *Req, cJSON *Value)
{
    if(!Value) return ESP_FAIL;
    char *Text=cJSON_PrintUnformatted(Value); cJSON_Delete(Value);
    if(!Text) return ESP_FAIL;
    httpd_resp_set_type(Req,"application/json");
    httpd_resp_set_hdr(Req,"Cache-Control","no-store");
    httpd_resp_set_hdr(Req,"X-Content-Type-Options","nosniff");
    esp_err_t R=httpd_resp_sendstr(Req,Text); free(Text); return R;
}
static esp_err_t Error(httpd_req_t *Req, const char *Code, const char *Text)
{
    httpd_resp_set_status(Req, Code);
    httpd_resp_set_hdr(Req, "Connection", "close");
    cJSON *Value=cJSON_CreateObject();
    if(Value) { cJSON_AddStringToObject(Value,"error",Text); (void)Json(Req,Value); }
    return ESP_FAIL; /* Never reinterpret an unread PUT body as another request. */
}
static bool LocalRequest(httpd_req_t *Req)
{
    char Host[48], Origin[64], Expected[64];
    if(Stopping() || httpd_req_get_hdr_value_str(Req,"Host",Host,sizeof(Host)) != ESP_OK) return false;
    char Address[48]; snprintf(Address,sizeof(Address),"%s",Host);
    char *Port=strchr(Address,':');
    if(Port) { if(strcmp(Port,":80")) return false; *Port=0; }
    WifiNetworkStatus Network; WifiNetwork_GetStatus(&Network);
    if(!(Network.Hotspot && !strcmp(Address,"192.168.4.1")) &&
       !(Network.Connected && !strcmp(Address,Network.Address))) return false;
    if(httpd_req_get_hdr_value_len(Req,"Origin"))
    {
        if(httpd_req_get_hdr_value_str(Req,"Origin",Origin,sizeof(Origin)) != ESP_OK) return false;
        snprintf(Expected,sizeof(Expected),"http://%s",Address);
        if(strcmp(Origin,Expected))
        {
            snprintf(Expected,sizeof(Expected),"http://%s:80",Address);
            if(strcmp(Origin,Expected)) return false;
        }
    }
    return true;
}
static bool Authorized(httpd_req_t *Req)
{
    char Supplied[40];
    if(!LocalRequest(Req) || httpd_req_get_hdr_value_str(Req,"X-ChroMagic-Token",Supplied,sizeof(Supplied)) != ESP_OK ||
       !Token[0] || strcmp(Token,Supplied)) return false;
    Touch();
    httpd_resp_set_hdr(Req,"Cache-Control","no-store");
    httpd_resp_set_hdr(Req,"X-Content-Type-Options","nosniff");
    return true;
}
static cJSON *ReadJson(httpd_req_t *Req)
{
    char Type[64], Body[384];
    if(!Req->content_len || Req->content_len >= sizeof(Body) ||
       httpd_req_get_hdr_value_str(Req,"Content-Type",Type,sizeof(Type)) != ESP_OK ||
       (strcmp(Type,"application/json") && strcmp(Type,"application/json; charset=utf-8"))) return NULL;
    size_t Read=0;
    while(Read < Req->content_len && !Stopping())
    {
        int N=httpd_req_recv(Req,Body+Read,Req->content_len-Read);
        if(N<=0) return NULL;
        Read+=N;
    }
    if(Read != Req->content_len || memchr(Body,0,Read)) return NULL;
    Body[Read]=0;
    if(strstr(Body,"\\u0000")) { memset(Body,0,sizeof(Body)); return NULL; }
    cJSON *Value=cJSON_ParseWithLengthOpts(Body,Read+1,NULL,true);
    memset(Body,0,sizeof(Body));
    if(!cJSON_IsObject(Value)) { cJSON_Delete(Value); return NULL; }
    return Value;
}
static esp_err_t Pair(httpd_req_t *Req)
{
    if(!LocalRequest(Req)) return Error(Req,"403 Forbidden","Use the address shown on the Chromatic.");
    int64_t Now=esp_timer_get_time();
    if(Now < PairBlockedUntil) return Error(Req,"429 Too Many Requests","Wait 30 seconds before pairing again.");
    cJSON *Body=ReadJson(Req);
    cJSON *Code=cJSON_GetObjectItemCaseSensitive(Body,"code");
    char Supplied[13]={0};
    if(cJSON_IsString(Code) && strlen(Code->valuestring)==6)
        for(unsigned I=0;I<6;++I) Supplied[I]=Code->valuestring[I];
    cJSON_Delete(Body);
    WifiFilesStatus Current; Snapshot(&Current);
    if(!Supplied[0] || strcmp(Supplied,Current.AccessCode))
    {
        if(++PairFailures >= 5) { PairFailures=0; PairBlockedUntil=Now+30000000; }
        return Error(Req,"401 Unauthorized","Type the six-digit code on the Chromatic's Wi-Fi screen. The Wi-Fi password is separate.");
    }
    PairFailures=0; Touch();
    cJSON *Reply=cJSON_CreateObject();
    if(Reply) { cJSON_AddStringToObject(Reply,"token",Token); cJSON_AddNumberToObject(Reply,"api_version",1); }
    return Json(Req,Reply);
}
static esp_err_t GetStatus(httpd_req_t *Req)
{
    if(!Authorized(Req)) return Error(Req,"401 Unauthorized","Pair with the Chromatic first.");
    WifiFilesStatus Current; Snapshot(&Current);
    WifiNetworkStatus *N=&Current.Network;
    cJSON *Reply=cJSON_CreateObject();
    if(!Reply) return ESP_FAIL;
    cJSON_AddNumberToObject(Reply,"api_version",1);
    cJSON_AddStringToObject(Reply,"mode",N->Connected ? "router" : N->Hotspot ? "hotspot" : "connecting");
    cJSON_AddBoolToObject(Reply,"router_connected",N->Connected);
    cJSON_AddBoolToObject(Reply,"network_saved",N->Configured);
    cJSON_AddStringToObject(Reply,"router_ssid",N->SSID);
    cJSON_AddStringToObject(Reply,"router_ip",N->Connected ? N->Address : "");
    cJSON_AddBoolToObject(Reply,"hotspot_active",N->Hotspot);
    cJSON_AddStringToObject(Reply,"hotspot_ssid",N->HotspotSSID);
    cJSON_AddStringToObject(Reply,"hotspot_ip",N->Hotspot ? "192.168.4.1" : "");
    cJSON_AddStringToObject(Reply,"message",N->Message);
    cJSON_AddNumberToObject(Reply,"max_upload_bytes",128*1024*1024);
    cJSON_AddBoolToObject(Reply,"overwrite_supported",false);
    cJSON_AddNumberToObject(Reply,"idle_timeout_seconds",600);
    cJSON_AddNumberToObject(Reply,"free_heap",heap_caps_get_free_size(MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(Reply,"largest_free_block",heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(Reply,"httpd_stack_free",uxTaskGetStackHighWaterMark(NULL));
    return Json(Req,Reply);
}
static esp_err_t StartScan(httpd_req_t *Req)
{
    if(!Authorized(Req)) return Error(Req,"401 Unauthorized","Pair with the Chromatic first.");
    if(WifiNetwork_RequestScan()!=ESP_OK) return Error(Req,"409 Conflict","A scan or network change is already in progress.");
    httpd_resp_set_status(Req,"202 Accepted"); httpd_resp_set_type(Req,"application/json");
    return httpd_resp_sendstr(Req,"{\"scanning\":true}");
}
static esp_err_t GetScan(httpd_req_t *Req)
{
    if(!Authorized(Req)) return Error(Req,"401 Unauthorized","Pair with the Chromatic first.");
    WifiScanStatus Scan; WifiNetwork_GetScan(&Scan);
    cJSON *Reply=cJSON_CreateObject(); if(!Reply) return ESP_FAIL;
    cJSON_AddBoolToObject(Reply,"scanning",Scan.Busy);
    cJSON_AddStringToObject(Reply,"error",Scan.Error);
    cJSON *List=cJSON_AddArrayToObject(Reply,"networks");
    for(unsigned I=0;List && I<Scan.Count;++I)
    {
        WifiScanEntry *E=&Scan.Entries[I]; cJSON *N=cJSON_CreateObject(); if(!N) break;
        cJSON_AddStringToObject(N,"ssid",E->SSID); cJSON_AddNumberToObject(N,"rssi",E->RSSI);
        cJSON_AddBoolToObject(N,"secure",E->Secure); cJSON_AddBoolToObject(N,"supported",E->Supported);
        cJSON_AddItemToArray(List,N);
    }
    return Json(Req,Reply);
}
static esp_err_t ConfigureNetwork(httpd_req_t *Req)
{
    if(!Authorized(Req)) return Error(Req,"401 Unauthorized","Pair with the Chromatic first.");
    cJSON *Body=ReadJson(Req);
    if(!Body) return Error(Req,"400 Bad Request","Expected a JSON network configuration.");
    esp_err_t R;
    if(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(Body,"forget"))) R=WifiNetwork_Forget();
    else
    {
        cJSON *SSID=cJSON_GetObjectItemCaseSensitive(Body,"ssid"), *Password=cJSON_GetObjectItemCaseSensitive(Body,"password");
        WifiCredentials Credentials={0};
        bool Valid=cJSON_IsString(SSID) && cJSON_IsString(Password) && strlen(SSID->valuestring)<=32 && strlen(Password->valuestring)<=64;
        if(Valid) { strcpy(Credentials.SSID,SSID->valuestring); strcpy(Credentials.Password,Password->valuestring); }
        R=Valid ? WifiNetwork_Configure(&Credentials) : ESP_ERR_INVALID_ARG;
        memset(&Credentials,0,sizeof(Credentials));
        if(cJSON_IsString(Password)) memset(Password->valuestring,0,strlen(Password->valuestring));
    }
    cJSON_Delete(Body);
    if(R == ESP_ERR_INVALID_STATE) return Error(Req,"409 Conflict","Wait for the network scan to finish, then try again.");
    if(R != ESP_OK) return Error(Req,R==ESP_ERR_INVALID_ARG ? "400 Bad Request" : "500 Internal Server Error",
        R==ESP_ERR_INVALID_ARG ? "Use a 1-32 byte SSID and a valid WPA2 password (or empty for an open network)." : "Could not save Wi-Fi settings.");
    httpd_resp_set_status(Req,"202 Accepted");
    httpd_resp_set_type(Req,"application/json");
    return httpd_resp_sendstr(Req,"{\"ok\":true,\"message\":\"Settings saved; connection change queued.\"}");
}
static bool Path(httpd_req_t *Req, char *Out)
{
    /* The only query parameter is path. Never decode twice. */
    const char *Query = strchr(Req->uri, '?');
    char Relative[WIFI_FILE_PATH_SIZE];
    return Query && strncmp(Query + 1, "path=", 5) == 0 && !strchr(Query + 6, '&') &&
        WifiFile_DecodePath(Query + 6, Relative, sizeof(Relative)) &&
        WifiFile_Join(SDCARD_MOUNT_POINT, Relative, Out, WIFI_FILE_PATH_SIZE);
}
static esp_err_t Home(httpd_req_t *Req)
{
    if(!LocalRequest(Req)) return Error(Req,"403 Forbidden","Use the address shown on the Chromatic.");
    Touch();
    httpd_resp_set_type(Req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(Req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(Req, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(Req, "Content-Security-Policy", "default-src 'self'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; img-src 'self' blob: data:; base-uri 'none'; frame-ancestors 'none'; form-action 'none'");
    /* The public page contains no credentials or access tokens. */
    return httpd_resp_send(Req,(const char *)PageStart,PageEnd-PageStart-1);
}

/* Listing rows are batched into one static buffer: two tiny chunks plus a cJSON
 * allocation per entry starved the ~5 KB of free heap on big folders, and the
 * send then timed out mid-listing (2026-11-17). httpd runs one handler at a time. */
typedef struct { httpd_req_t *Req; esp_err_t Result; size_t Used; } ListContext;
static char ListBuffer[512];

static bool ListFlush(ListContext *List)
{
    if (List->Used && List->Result == ESP_OK)
        List->Result = httpd_resp_send_chunk(List->Req, ListBuffer, List->Used);
    List->Used = 0;
    return List->Result == ESP_OK;
}

static bool ListPut(ListContext *List, const char *Text, size_t Length)
{
    while (Length)
    {
        if (List->Used == sizeof(ListBuffer) && !ListFlush(List)) return false;
        size_t Count = sizeof(ListBuffer) - List->Used;
        if (Count > Length) Count = Length;
        memcpy(ListBuffer + List->Used, Text, Count);
        List->Used += Count; Text += Count; Length -= Count;
    }
    return true;
}

static bool ListPutName(ListContext *List, const char *Name)
{
    for (const unsigned char *C = (const unsigned char *)Name; *C; ++C)
    {
        char Escaped[7];
        if (*C == '"' || *C == '\\') { Escaped[0] = '\\'; Escaped[1] = *C; if (!ListPut(List, Escaped, 2)) return false; }
        else if (*C < 0x20) { snprintf(Escaped, sizeof(Escaped), "\\u%04x", *C); if (!ListPut(List, Escaped, 6)) return false; }
        else if (!ListPut(List, (const char *)C, 1)) return false;
    }
    return true;
}

static bool ListEntry(const char *Name, bool Directory, uint64_t Size, void *Context)
{
    ListContext *List = Context;
    if (Stopping()) { List->Result = ESP_FAIL; return false; }
    if (WifiFile_IsInternal(Name)) return true;
    char Tail[64];
    const int TailLength = snprintf(Tail, sizeof(Tail), "\",\"directory\":%s,\"size\":%llu}\n",
                                    Directory ? "true" : "false", (unsigned long long)Size);
    bool Ok = ListPut(List, "{\"name\":\"", 9) && ListPutName(List, Name) && ListPut(List, Tail, TailLength);
    Touch();
    return Ok;
}

static esp_err_t List(httpd_req_t *Req)
{
    if (!Authorized(Req)) return Error(Req, "401 Unauthorized", "Pair with the Chromatic first.");
    char Folder[WIFI_FILE_PATH_SIZE];
    if (!Path(Req, Folder)) return Error(Req, "400 Bad Request", "Invalid folder path.");
    struct stat Info;
    if (stat(Folder, &Info) != 0 || !S_ISDIR(Info.st_mode)) return Error(Req, "404 Not Found", "Folder unavailable.");
    httpd_resp_set_type(Req, "application/x-ndjson");
    ListContext Context = { .Req = Req, .Result = ESP_OK, .Used = 0 };
    /* One pass: a stat() per entry rescans the folder, which made big folders take minutes. */
    const esp_err_t Listed = SDList_Folder(Folder, ListEntry, &Context);
    if (Listed != ESP_OK || !ListFlush(&Context) || Stopping()) return ESP_FAIL;
    return httpd_resp_send_chunk(Req, NULL, 0);
}
/* Everything a download holds stays allocated while its data waits to be sent.
 * With a 4 KB buffer and ~10 KB free, an 8 KB save stopped at 2,696 bytes,
 * about one send queue (2026-12-12): probably too little left for the driver. */
enum { kDownloadBlock = 1024 };
static esp_err_t Download(httpd_req_t *Req)
{
    if (!Authorized(Req)) return Error(Req, "401 Unauthorized", "Pair with the Chromatic first.");
    char Name[WIFI_FILE_PATH_SIZE];
    if (!Path(Req, Name)) return Error(Req, "400 Bad Request", "Invalid file path.");
    struct stat Info;
    if (stat(Name, &Info) != 0 || !S_ISREG(Info.st_mode)) return Error(Req, "404 Not Found", "File unavailable.");
    FILE *File = fopen(Name, "rb");
    if (!File) return Error(Req, "500 Internal Server Error", "Could not open file.");
    (void)setvbuf(File, NULL, _IONBF, 0);   /* reads go straight to Buffer: no second 1 KB buffer */
    char *Buffer = malloc(kDownloadBlock);
    if (!Buffer) { fclose(File); return Error(Req, "503 Service Unavailable", "Not enough memory."); }
    httpd_resp_set_type(Req, "application/octet-stream");
    httpd_resp_set_hdr(Req, "Content-Disposition", "attachment");
    esp_err_t Result = ESP_OK;
    size_t Count, Total = 0;
    while (!Stopping() && (Count = fread(Buffer, 1, kDownloadBlock, File)))
    {
        Result = httpd_resp_send_chunk(Req, Buffer, Count);
        if (Result != ESP_OK) break;
        Total += Count; Touch();
    }
    if (ferror(File) || Stopping() || Total != Info.st_size) Result = ESP_FAIL;
    if (fclose(File) != 0) Result = ESP_FAIL;
    free(Buffer);
    if (Result != ESP_OK) printf("WIFI_FILES download stopped at %u/%u heap8=%u\n", (unsigned)Total, (unsigned)Info.st_size, (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
    return Result == ESP_OK ? httpd_resp_send_chunk(Req, NULL, 0) : Result;
}
enum { kUploadStallLimit = 6 };   /* about 30 s without data ends an upload */

static esp_err_t Upload(httpd_req_t *Req)
{
    if (!Authorized(Req)) return Error(Req, "401 Unauthorized", "Pair with the Chromatic first.");
    if (Req->content_len > 128 * 1024 * 1024) return Error(Req, "413 Content Too Large", "Maximum file size is 128 MB.");
    char Name[WIFI_FILE_PATH_SIZE];
    if (!Path(Req, Name)) return Error(Req, "400 Bad Request", "Invalid file path.");
    struct stat Info;
    if (stat(Name, &Info) == 0) return Error(Req, "409 Conflict", "A file or folder with this name already exists. Existing files are kept.");
    WifiFileUpload *Transfer = calloc(1, sizeof(*Transfer));
    /* With Wi-Fi running internal RAM is tight; a smaller buffer only costs speed. */
    size_t BufferSize = 2048;
    char *Buffer = malloc(BufferSize);
    if (!Buffer) Buffer = malloc(BufferSize = 1024);
    if (!Transfer || !Buffer) { free(Transfer); free(Buffer); return Error(Req, "503 Service Unavailable", "Not enough memory."); }
    bool Ok = WifiFile_Begin(Transfer, Name, Req->content_len, esp_random());
    unsigned Stalls = 0;
    while (Ok && Transfer->Written < Transfer->Expected && !Stopping())
    {
        size_t Left = Transfer->Expected - Transfer->Written;
        int Count = httpd_req_recv(Req, Buffer, Left < BufferSize ? Left : BufferSize);
        /* Each receive waits recv_wait_timeout (5 s). Weak Wi-Fi or a slow SD
         * write can pause a batch that long, so allow a few quiet periods. */
        if (Count == HTTPD_SOCK_ERR_TIMEOUT && ++Stalls < kUploadStallLimit) continue;
        if (Count <= 0) { printf("WIFI_FILES upload recv=%d at %u/%u\n", Count, (unsigned)Transfer->Written, (unsigned)Transfer->Expected); Ok = false; break; }
        Stalls = 0;
        Ok = WifiFile_Write(Transfer, Buffer, Count); Touch();
        if (!Ok) printf("WIFI_FILES upload sd_write failed at %u errno=%d\n", (unsigned)Transfer->Written, errno);
    }
    Ok = Ok && !Stopping();
    if (Ok) Ok = WifiFile_Finish(Transfer);
    else WifiFile_Abort(Transfer);
    free(Transfer); free(Buffer);
    if (!Ok) return Error(Req, "500 Internal Server Error", "Upload incomplete. Check SD space and retry; existing files were kept.");
    httpd_resp_set_status(Req, "201 Created");
    httpd_resp_set_type(Req,"application/json");
    return httpd_resp_sendstr(Req,"{\"ok\":true}");
}
static esp_err_t MakeDirectory(httpd_req_t *Req)
{
    if (!Authorized(Req)) return Error(Req, "401 Unauthorized", "Pair with the Chromatic first.");
    char Name[WIFI_FILE_PATH_SIZE];
    if (!Path(Req, Name) || Req->content_len) return Error(Req, "400 Bad Request", "Invalid folder request.");
    if (mkdir(Name, 0775) != 0) return Error(Req, "409 Conflict", "Could not create folder. Check its name, parent and SD space.");
    httpd_resp_set_status(Req, "201 Created");
    httpd_resp_set_type(Req,"application/json");
    return httpd_resp_sendstr(Req,"{\"ok\":true}");
}
/* Removes one file (never a folder): the installer's "Remove games". */
static esp_err_t Remove(httpd_req_t *Req)
{
    if (!Authorized(Req)) return Error(Req, "401 Unauthorized", "Pair with the Chromatic first.");
    char Name[WIFI_FILE_PATH_SIZE];
    if (!Path(Req, Name) || Req->content_len) return Error(Req, "400 Bad Request", "Invalid file path.");
    Touch();
    struct stat Info;
    if (stat(Name, &Info) || !S_ISREG(Info.st_mode)) return Error(Req, "404 Not Found", "File unavailable.");
    if (unlink(Name) != 0) return Error(Req, "409 Conflict", "Could not delete the file.");
    httpd_resp_set_type(Req, "application/json");
    return httpd_resp_sendstr(Req, "{\"ok\":true}");
}
static esp_err_t Checksum(httpd_req_t *Req)
{
    if(!Authorized(Req)) return Error(Req,"401 Unauthorized","Pair with the Chromatic first.");
    char Name[WIFI_FILE_PATH_SIZE];
    if(!Path(Req,Name)) return Error(Req,"400 Bad Request","Invalid file path.");
    struct stat Info;
    if(stat(Name,&Info) || !S_ISREG(Info.st_mode)) return Error(Req,"404 Not Found","File unavailable.");
    size_t BufferSize=4096; FILE *File=fopen(Name,"rb"); char *Buffer=malloc(BufferSize);
    if(!Buffer) Buffer=malloc(BufferSize=1024);
    if(!File || !Buffer) { if(File)fclose(File); free(Buffer); return Error(Req,"503 Service Unavailable","File or memory unavailable."); }
    uint32_t CRC=0; size_t Total=0, Count;
    while(!Stopping() && (Count=fread(Buffer,1,BufferSize,File)))
    { CRC=esp_rom_crc32_le(CRC,(const uint8_t *)Buffer,Count); Total+=Count; Touch(); }
    bool Ok=!Stopping() && !ferror(File) && Total==Info.st_size;
    if(fclose(File)) Ok=false;
    free(Buffer);
    if(!Ok) return Error(Req,"500 Internal Server Error","Could not checksum the complete file.");
    char Hex[9]; snprintf(Hex,sizeof(Hex),"%08lx",(unsigned long)CRC);
    cJSON *Reply=cJSON_CreateObject();
    if(Reply) { cJSON_AddStringToObject(Reply,"crc32",Hex); cJSON_AddNumberToObject(Reply,"bytes",Total); }
    return Json(Req,Reply);
}
/* ---- Cartridge flash for the installer's Cartridge tab (GB core) ----
 * POST open, GET read?offset&length (<= 64 KiB, binary), POST erase?offset
 * (one 64 KiB block), PUT write?offset (body: whole 1 KiB blocks, <= 64 KiB),
 * GET crc?offset&length, POST close. Works without an SD card. */
static bool CardMounted;   /* the transfer task's SD mount (art goes there) */
static bool CartQuery(httpd_req_t *Req, uint32_t *pOffset, uint32_t *pLength)
{
    char Query[96], Value[16];
    if (httpd_req_get_url_query_str(Req, Query, sizeof(Query)) != ESP_OK) return false;
    if (httpd_query_key_value(Query, "offset", Value, sizeof(Value)) != ESP_OK) return false;
    char *End; *pOffset = strtoul(Value, &End, 10); if (*End) return false;
    if (pLength)
    {
        if (httpd_query_key_value(Query, "length", Value, sizeof(Value)) != ESP_OK) return false;
        *pLength = strtoul(Value, &End, 10); if (*End) return false;
    }
    return true;
}
static esp_err_t CartFailed(httpd_req_t *Req, esp_err_t Result)
{
    printf("WIFI_FILES cart error=%s\n", esp_err_to_name(Result));
    DiagLog_Append("wificart %s heap=%u", esp_err_to_name(Result), (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
    if (Result == ESP_ERR_INVALID_STATE) return Error(Req, "409 Conflict", "Start a Game Boy game first: only it can reach the cartridge.");
    if (Result == ESP_ERR_NOT_SUPPORTED) return Error(Req, "422 Unprocessable Content", "This cartridge's flash chip isn't supported.");
    if (Result == ESP_ERR_NOT_FOUND) return Error(Req, "404 Not Found", "No cartridge answered.");
    if (Result == ESP_ERR_INVALID_ARG) return Error(Req, "400 Bad Request", "Invalid cartridge range.");
    if (Result == ESP_ERR_NO_MEM) return Error(Req, "503 Service Unavailable", "Not enough memory.");
    char Text[64]; snprintf(Text, sizeof(Text), "Cartridge error %s.", esp_err_to_name(Result));
    return Error(Req, "500 Internal Server Error", Text);
}
static esp_err_t CartOpen(httpd_req_t *Req)
{
    if (!Authorized(Req)) return Error(Req, "401 Unauthorized", "Pair with the Chromatic first.");
    uint32_t Capacity = 0;
    const esp_err_t Result = CartStore_FlashBegin(&Capacity);
    if (Result != ESP_OK) return CartFailed(Req, Result);
    cJSON *Reply = cJSON_CreateObject();
    if (Reply) { cJSON_AddNumberToObject(Reply, "capacity", Capacity); cJSON_AddNumberToObject(Reply, "save", CartStore_FlashSaveSize()); }
    return Json(Req, Reply);
}
static esp_err_t CartRead(httpd_req_t *Req)
{
    if (!Authorized(Req)) return Error(Req, "401 Unauthorized", "Pair with the Chromatic first.");
    uint32_t Offset, Length;
    if (!CartQuery(Req, &Offset, &Length) || !Length || Length > 64 * 1024 || (Length & 1023u))
        return Error(Req, "400 Bad Request", "Invalid cartridge range.");
    /* The cart session's own buffer: no allocation here (RAM is tight). */
    const uint8_t *Data = NULL;
    uint32_t Blocks = Length / 1024u;
    esp_err_t Result = CartStore_FlashReadShared(Offset, &Blocks, &Data);   /* checked before any data */
    if (Result != ESP_OK) return CartFailed(Req, Result);
    httpd_resp_set_type(Req, "application/octet-stream");
    for (uint32_t At = 0; Result == ESP_OK && At < Length && !Stopping(); )
    {
        if (At) { Blocks = (Length - At) / 1024u; Result = CartStore_FlashReadShared(Offset + At, &Blocks, &Data); }
        if (Result == ESP_OK) Result = httpd_resp_send_chunk(Req, (const char *)Data, Blocks * 1024u);
        At += Blocks * 1024u;
        Touch();
    }
    if (Result != ESP_OK || Stopping()) { DiagLog_Append("wificart read %s", esp_err_to_name(Result)); return ESP_FAIL; }
    return httpd_resp_send_chunk(Req, NULL, 0);
}
static esp_err_t CartErase(httpd_req_t *Req)
{
    if (!Authorized(Req)) return Error(Req, "401 Unauthorized", "Pair with the Chromatic first.");
    uint32_t Offset;
    if (!CartQuery(Req, &Offset, NULL) || Req->content_len) return Error(Req, "400 Bad Request", "Invalid cartridge range.");
    const esp_err_t Result = CartStore_FlashErase(Offset);
    Touch();
    if (Result != ESP_OK) return CartFailed(Req, Result);
    httpd_resp_set_type(Req, "application/json");
    return httpd_resp_sendstr(Req, "{\"ok\":true}");
}
static esp_err_t CartWrite(httpd_req_t *Req)
{
    if (!Authorized(Req)) return Error(Req, "401 Unauthorized", "Pair with the Chromatic first.");
    uint32_t Offset;
    if (!CartQuery(Req, &Offset, NULL) || !Req->content_len || Req->content_len > 64 * 1024 || (Req->content_len & 1023u))
        return Error(Req, "400 Bad Request", "Invalid cartridge range.");
    uint8_t *Block = malloc(1024);
    if (!Block) return Error(Req, "503 Service Unavailable", "Not enough memory.");
    esp_err_t Result = ESP_OK;
    unsigned Stalls = 0;
    for (size_t Done = 0; Result == ESP_OK && Done < Req->content_len; )
    {
        size_t Got = 0;
        while (Got < 1024)
        {
            const int Count = httpd_req_recv(Req, (char *)Block + Got, 1024 - Got);
            if (Count == HTTPD_SOCK_ERR_TIMEOUT && ++Stalls < kUploadStallLimit) continue;
            if (Count <= 0 || Stopping()) { Result = ESP_FAIL; break; }
            Stalls = 0; Got += Count;
        }
        if (Result == ESP_OK) Result = CartStore_FlashProgram(Offset + Done, Block);
        Done += 1024; Touch();
    }
    free(Block);
    if (Result == ESP_FAIL) return Error(Req, "500 Internal Server Error", "The upload stopped. Write it again.");
    if (Result != ESP_OK) return CartFailed(Req, Result);
    httpd_resp_set_type(Req, "application/json");
    return httpd_resp_sendstr(Req, "{\"ok\":true}");
}
/* GET save?offset&length: the cart's save memory; PUT save?offset: write it
 * (whole 1 KiB blocks, read back). */
static esp_err_t CartSaveRead(httpd_req_t *Req)
{
    if (!Authorized(Req)) return Error(Req, "401 Unauthorized", "Pair with the Chromatic first.");
    uint32_t Offset, Length;
    if (!CartQuery(Req, &Offset, &Length) || !Length || Length > 128 * 1024 || (Length & 1023u))
        return Error(Req, "400 Bad Request", "Invalid save range.");
    uint8_t *Block = malloc(1024);
    if (!Block) return Error(Req, "503 Service Unavailable", "Not enough memory.");
    esp_err_t Result = CartStore_FlashSaveRead(Offset, Block);
    if (Result != ESP_OK) { free(Block); return CartFailed(Req, Result); }
    httpd_resp_set_type(Req, "application/octet-stream");
    for (uint32_t At = 0; Result == ESP_OK && At < Length && !Stopping(); At += 1024)
    {
        if (At) Result = CartStore_FlashSaveRead(Offset + At, Block);
        if (Result == ESP_OK) Result = httpd_resp_send_chunk(Req, (const char *)Block, 1024);
        Touch();
    }
    free(Block);
    if (Result != ESP_OK || Stopping()) return ESP_FAIL;
    return httpd_resp_send_chunk(Req, NULL, 0);
}
static esp_err_t CartSaveWrite(httpd_req_t *Req)
{
    if (!Authorized(Req)) return Error(Req, "401 Unauthorized", "Pair with the Chromatic first.");
    uint32_t Offset;
    if (!CartQuery(Req, &Offset, NULL) || !Req->content_len || Req->content_len > 128 * 1024 || (Req->content_len & 1023u))
        return Error(Req, "400 Bad Request", "Invalid save range.");
    uint8_t *Block = malloc(1024);
    if (!Block) return Error(Req, "503 Service Unavailable", "Not enough memory.");
    esp_err_t Result = ESP_OK;
    unsigned Stalls = 0;
    for (size_t Done = 0; Result == ESP_OK && Done < Req->content_len; Done += 1024)
    {
        size_t Got = 0;
        while (Got < 1024)
        {
            const int Count = httpd_req_recv(Req, (char *)Block + Got, 1024 - Got);
            if (Count == HTTPD_SOCK_ERR_TIMEOUT && ++Stalls < kUploadStallLimit) continue;
            if (Count <= 0 || Stopping()) { Result = ESP_FAIL; break; }
            Stalls = 0; Got += Count;
        }
        if (Result == ESP_OK) Result = CartStore_FlashSaveWrite(Offset + Done, Block);
        Touch();
    }
    free(Block);
    if (Result == ESP_FAIL) return Error(Req, "500 Internal Server Error", "The upload stopped. Write it again.");
    if (Result != ESP_OK) return CartFailed(Req, Result);
    httpd_resp_set_type(Req, "application/json");
    return httpd_resp_sendstr(Req, "{\"ok\":true}");
}
static esp_err_t CartCrc(httpd_req_t *Req)
{
    if (!Authorized(Req)) return Error(Req, "401 Unauthorized", "Pair with the Chromatic first.");
    uint32_t Offset, Length, Crc = 0;
    if (!CartQuery(Req, &Offset, &Length)) return Error(Req, "400 Bad Request", "Invalid cartridge range.");
    const esp_err_t Result = CartStore_FlashCrc(Offset, Length, &Crc);
    Touch();
    if (Result != ESP_OK) return CartFailed(Req, Result);
    char Hex[9]; snprintf(Hex, sizeof(Hex), "%08lx", (unsigned long)Crc);
    cJSON *Reply = cJSON_CreateObject();
    if (Reply) cJSON_AddStringToObject(Reply, "crc32", Hex);
    return Json(Req, Reply);
}
static esp_err_t CartClose(httpd_req_t *Req)
{
    if (!Authorized(Req)) return Error(Req, "401 Unauthorized", "Pair with the Chromatic first.");
    const size_t Games = CartStore_FlashIsOpen() ? CartStore_FlashEnd(CardMounted) : 0;
    cJSON *Reply = cJSON_CreateObject();
    if (Reply) cJSON_AddNumberToObject(Reply, "games", (double)Games);
    return Json(Req, Reply);
}

static esp_err_t StartServer(void)
{
    httpd_config_t Config = HTTPD_DEFAULT_CONFIG();
    Config.stack_size = 6144;   /* RAM is tight with Wi-Fi up; /api/status reports the headroom */
    Config.max_open_sockets = 2;
    Config.lru_purge_enable = true;
    Config.recv_wait_timeout = 5; Config.send_wait_timeout = 5;
    Config.max_uri_handlers = 20;
    esp_err_t Result = httpd_start(&Server, &Config);
    if (Result != ESP_OK) return Result;
    const httpd_uri_t Routes[] = {
        {.uri="/", .method=HTTP_GET, .handler=Home},
        {.uri="/api/session", .method=HTTP_POST, .handler=Pair},
        {.uri="/api/status", .method=HTTP_GET, .handler=GetStatus},
        {.uri="/api/networks", .method=HTTP_POST, .handler=StartScan},
        {.uri="/api/networks", .method=HTTP_GET, .handler=GetScan},
        {.uri="/api/network", .method=HTTP_POST, .handler=ConfigureNetwork},
        {.uri="/api/checksum", .method=HTTP_GET, .handler=Checksum},
        {.uri="/api/list", .method=HTTP_GET, .handler=List},
        {.uri="/api/file", .method=HTTP_GET, .handler=Download},
        {.uri="/api/file", .method=HTTP_PUT, .handler=Upload},
        {.uri="/api/file", .method=HTTP_DELETE, .handler=Remove},
        {.uri="/api/folder", .method=HTTP_POST, .handler=MakeDirectory},
        {.uri="/api/cart/open", .method=HTTP_POST, .handler=CartOpen},
        {.uri="/api/cart/read", .method=HTTP_GET, .handler=CartRead},
        {.uri="/api/cart/erase", .method=HTTP_POST, .handler=CartErase},
        {.uri="/api/cart/write", .method=HTTP_PUT, .handler=CartWrite},
        {.uri="/api/cart/crc", .method=HTTP_GET, .handler=CartCrc},
        {.uri="/api/cart/close", .method=HTTP_POST, .handler=CartClose},
        {.uri="/api/cart/save", .method=HTTP_GET, .handler=CartSaveRead},
        {.uri="/api/cart/save", .method=HTTP_PUT, .handler=CartSaveWrite},
    };
    for (unsigned I = 0; I < sizeof(Routes)/sizeof(Routes[0]); ++I)
        if ((Result = httpd_register_uri_handler(Server, &Routes[I])) != ESP_OK) return Result;
    return ESP_OK;
}
static void TransferTask(void *Arg)
{
    (void)Arg;
    sdmmc_card_t *Card = NULL;
    bool Lease = false, Wifi = false, Idle = false;
    const char *Failure = "Wi-Fi couldn't start.";
    esp_err_t Result = PCBackup_BeginWireless();
    LYNX_STEP("wifi lease %s", esp_err_to_name(Result));
    LYNX_HEAP("lease");
    if (Result != ESP_OK) { Failure = "Turn USB transfers off first."; goto Cleanup; }
    Lease = true;
    if (Stopping()) goto Cleanup;
    printf("WIFI_FILES before_sd heap8=%u largest_dma=%u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
    Result = SDCard_MountPhysical(&Card);
    LYNX_STEP("wifi sd %s", esp_err_to_name(Result));
    /* No card: still start, for the installer's Cartridge tab (file requests
     * then find no folders). */
    if (Result != ESP_OK) { printf("WIFI_FILES no_sd=%s (cartridge only)\n", esp_err_to_name(Result)); Card = NULL; }
    CardMounted = Card != NULL;
    printf("WIFI_FILES before_radio heap8=%u largest_dma=%u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
    Result=WifiNetwork_Start(false);
    LYNX_STEP("wifi radio %s", esp_err_to_name(Result));
    LYNX_HEAP("radio");
    if(Result != ESP_OK) goto Cleanup;
    Wifi=true;
    unsigned char Random[22]; esp_fill_random(Random,sizeof(Random));
    char Code[13]={0};
    uint32_t CodeValue; memcpy(&CodeValue,Random,sizeof(CodeValue));
    snprintf(Code,sizeof(Code),"%06lu",(unsigned long)(CodeValue % 1000000));
    for(unsigned I=0;I<16;++I)snprintf(Token+I*2,3,"%02x",Random[I+6]);
    portENTER_CRITICAL(&Lock); memcpy(Status.AccessCode,Code,sizeof(Code)); portEXIT_CRITICAL(&Lock);
    PairFailures=0; PairBlockedUntil=0;
    Result = CartBackup_SetPCMode(true);
    LYNX_STEP("wifi pcmode %s", esp_err_to_name(Result));
    if (Result != ESP_OK) goto Cleanup;
    printf("WIFI_FILES before_http heap8=%u largest_dma=%u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
    Result = StartServer();
    LYNX_STEP("wifi server %s", esp_err_to_name(Result));
    LYNX_HEAP("server");
    if (Result != ESP_OK) goto Cleanup;
    portENTER_CRITICAL(&Lock);
    Status.Ready = true; LastActivity = esp_timer_get_time();
    portEXIT_CRITICAL(&Lock);
    printf("WIFI_FILES ready heap8=%u largest_dma=%u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
    uint32_t Ticks = 0, SeenDisconnects = WifiNetwork_Disconnects(NULL);
    while (!Stopping())
    {
        vTaskDelay(pdMS_TO_TICKS(200));
        uint8_t Reason = 0; uint32_t Disconnects = WifiNetwork_Disconnects(&Reason);
        if (Disconnects != SeenDisconnects) { SeenDisconnects = Disconnects; printf("WIFI_FILES disconnect reason=%u count=%lu\n", Reason, (unsigned long)Disconnects); }
        if (++Ticks % 10 == 0)
            printf("WIFI_FILES heap8=%u min=%u largest=%u dma=%u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                   (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                   (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
        Result = WifiNetwork_Poll();
        if(Result != ESP_OK) { Failure="The Wi-Fi radio stopped."; break; }
        /* A cartridge session (installer) holds the cartridge itself meanwhile. */
        Result = CartStore_FlashIsOpen() ? ESP_OK : CartBackup_SetPCMode(true);
        if (Result != ESP_OK) { Failure = "File transfers stopped."; break; }
        portENTER_CRITICAL(&Lock);
        Idle = esp_timer_get_time() - LastActivity > 10LL * 60 * 1000000;
        portEXIT_CRITICAL(&Lock);
        if (Idle) break;
    }
Cleanup:
    portENTER_CRITICAL(&Lock); StopRequested = true; Status.Ready = false; portEXIT_CRITICAL(&Lock);
    if (Result == ESP_ERR_NO_MEM) Failure = "Not enough memory.";
    Message("Turning Wi-Fi off...");
    if (Server) { httpd_stop(Server); Server = NULL; }
    if (CartStore_FlashIsOpen()) (void)CartStore_FlashEnd(Card != NULL);
    if (Wifi) WifiNetwork_Stop();
    memset(Token,0,sizeof(Token));
    if (Card)
    {
        esp_err_t Unmount = SDCard_Unmount(Card);
        if (Unmount != ESP_OK) { Result = Unmount; Failure = "The SD card didn't close."; }
    }
    if (Lease)
    {
        esp_err_t Release = PCBackup_EndWireless();
        if (Release != ESP_OK) { Result = Release; Failure = "File transfers didn't close."; }
    }
    printf("WIFI_FILES stopped error=%s heap8=%u\n", esp_err_to_name(Result), (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
    portENTER_CRITICAL(&Lock);
    memset(&Status, 0, sizeof(Status));
    snprintf(Status.Message, sizeof(Status.Message), "%s", Result != ESP_OK ? Failure : Idle ? "Idle for 10 minutes." : "");
    portEXIT_CRITICAL(&Lock);
    vTaskDelete(NULL);
}
static void Start(void)
{
    /* With the Atari Lynx core loaded, Wi-Fi Files started, but the menu then stopped
     * responding and froze on screen (2026-11-18; long static images leave a fading ghost
     * on the LCD). Until that's understood, Wi-Fi needs a Game Boy or Game Gear core
     * (the NES core shares the Lynx core's stub cartridge engine: untested, refused too). */
    if (CoreSwitch_HasCartStub())
    {
        LYNX_STEP("wifi refused: Lynx/NES core");
        Message("Start a Game Boy game first.");
        return;
    }
    if (WifiLink_IsActive()) { Message("TURN LINK CABLE OFF"); return; }
    if (LinkPort_User() == kLinkPort_Partner) { Message("TURN TRADE PARTNER OFF"); return; }
    portENTER_CRITICAL(&Lock);
    if(Status.Busy)
    {
        portEXIT_CRITICAL(&Lock);
        return;
    }
    Status.Busy=true; StopRequested=false;
    snprintf(Status.Message,sizeof(Status.Message),"Saving and starting...");
    portEXIT_CRITICAL(&Lock);
    LYNX_STEP("wifi start");
    if (xTaskCreate(TransferTask, "wifi_files", 6144, NULL, 3, NULL) != pdPASS)
    {
        portENTER_CRITICAL(&Lock); Status.Busy = false; portEXIT_CRITICAL(&Lock);
        Message("Not enough memory.");
    }
}
static void Toggle(bool Enable)
{
    if(Enable) Start();
    else { portENTER_CRITICAL(&Lock); StopRequested=true; portEXIT_CRITICAL(&Lock); }
}
static bool ScanFromScreen(void) { return WifiNetwork_RequestScan() == ESP_OK; }
static bool JoinFromScreen(const char *SSID, const char *Password)
{
    WifiCredentials C={0};
    snprintf(C.SSID,sizeof(C.SSID),"%s",SSID);
    snprintf(C.Password,sizeof(C.Password),"%s",Password);
    esp_err_t R=WifiNetwork_Configure(&C);
    memset(&C,0,sizeof(C));
    return R==ESP_OK;
}
/* Diagnostics: free memory, and whether a cover-sized block (23,552 bytes) can be had. */
static int HeapCommand(int argc, char **argv)
{
    (void)argc; (void)argv;
    void *Probe = malloc(128 * 92 * 2);
    printf("HEAPINFO heap8=%u largest8=%u largest_dma=%u exec=%u largest_exec=%u cover_alloc=%u\n",
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA),
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_EXEC | MALLOC_CAP_32BIT),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_EXEC | MALLOC_CAP_32BIT), Probe != NULL);
    free(Probe);
    return 0;
}
/* Diagnostics: start or stop Wi-Fi Files as the Settings screen does. */
static int WifiFilesCommand(int argc, char **argv)
{
    if (argc == 2 && (!strcmp(argv[1], "on") || !strcmp(argv[1], "off"))) Toggle(!strcmp(argv[1], "on"));
    portENTER_CRITICAL(&Lock);
    const bool Busy = Status.Busy, Ready = Status.Ready;
    char Text[sizeof(Status.Message)]; memcpy(Text, Status.Message, sizeof(Text));
    portEXIT_CRITICAL(&Lock);
    printf("WIFIFILES busy=%u ready=%u message=%s\n", Busy, Ready, Text);
    return 0;
}
void WifiFiles_RegisterConsoleCommands(void)
{
    const esp_console_cmd_t Cmds[] = {
        {.command = "heapinfo", .help = "Report free memory (diagnostics)", .func = HeapCommand},
        {.command = "wififiles", .help = "Start or stop Wi-Fi Files (diagnostics)", .hint = "[on|off]", .func = WifiFilesCommand},
    };
    for (unsigned I = 0; I < sizeof(Cmds) / sizeof(Cmds[0]); ++I) (void)esp_console_cmd_register(&Cmds[I]);
}
void WifiFiles_Init(void)
{
    WifiFilesUI_Register(Toggle,Snapshot);
    WifiFilesUI_RegisterNetwork(ScanFromScreen,WifiNetwork_GetScan,JoinFromScreen);
}
