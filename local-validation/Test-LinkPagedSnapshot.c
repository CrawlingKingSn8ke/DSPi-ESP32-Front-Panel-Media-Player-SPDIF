#include "hub_internal.h"
#include "fake_hub_io.h"
#include "fake_crypto.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); return 1; } } while (0)
static hub_t hub;
static fake_hub_io_t io;
static uint8_t blob[5920]={38,1,16,8,8,12,0x20,0x17};
static const dspi_identity_t paged={
    .serial="AC600BA9E6A6ED66",.platform={1,1,0x17,8,1,7,3},
    .platform_length=7,.uart_live=true,.notify_enabled=true,.has_uart_config=true,
};
void test_hub(void);
int check_failure_count(void);

static bool command(size_t i,uint16_t id,uint16_t length,uint16_t value)
{
    if(i>=io.submission_count) return false;
    const dspi_request_t *r=&io.submissions[i].request;
    return r->is_get && ((r->index&0xff00)|r->request)==id && r->value==value && r->length==length;
}
static void reply(size_t i,const uint8_t *bytes,uint16_t length)
{
    const dspi_reply_t r={.kind=DSPI_REPLY_ANSWERED,.status=DSPI_STATUS_OK,
                         .payload=bytes,.length=length};
    hub_reply(&hub,io.submissions[i].tag,&r);
}
static bool number_is(const cJSON *o,const char *k,int n)
{
    const cJSON *v=cJSON_GetObjectItemCaseSensitive(o,k);
    return cJSON_IsNumber(v) && v->valueint==n;
}
static void client_read(uint16_t id,uint16_t length)
{
    const uint8_t frame[]={LINK_FRAME_CMD_REQUEST,0,33,0,0,1,(uint8_t)id,0,0,0,
                           0,(uint8_t)(id>>8),(uint8_t)length,(uint8_t)(length>>8)};
    hub_commands_handle_frame(&hub,0,frame,sizeof(frame));
}
static void client_poll(unsigned page,unsigned req,unsigned len)
{
    char text[128];
    snprintf(text,sizeof(text),
             "{\"handle\":0,\"polls\":[{\"slot\":0,\"req\":%u,\"val\":0,\"idx\":%u,\"len\":%u,\"hz\":1}]}",
             req,page<<8,len);
    cJSON *msg=cJSON_Parse(text);
    hub_handle_poll_subscribe(&hub,0,7,msg);
    cJSON_Delete(msg);
}

static void auth_save(void *ctx,const hub_auth_store_t *store){(void)ctx;(void)store;}
static uint32_t auth_now(void *ctx){(void)ctx;return io.now_ms;}
static uint32_t auth_unix(void *ctx){(void)ctx;return 1800000000u;}
static int nybble(int c){return c>='0'&&c<='9'?c-'0':c>='A'&&c<='F'?c-'A'+10:-1;}

/* Stdio carries WebSocket messages without a LAN listener/firewall exception.
 * This mode uses the actual hub; only the Pico data and I/O are fixtures. */
static int console_peer(void)
{
    const hub_io_t native=fake_hub_io_init(&io);
    hub_config_t cfg={.board=&BOARD_TABLE_ESP32S3,.version="1.5.1",.max_sessions=1};
    const uint8_t mac[6]={2,1,2,3,4,5}, random[16]={1,2,3};
    settings_model_defaults(&cfg.settings,cfg.board,mac,random);
    const hub_auth_io_t crypto={.random=fake_random,.sha256=fake_sha256,
      .pbkdf2=fake_pbkdf2,.save=auth_save,.now_ms=auth_now,.unix_time=auth_unix};
    fake_crypto_reset();
    hub_init(&hub,&native,&cfg,&crypto,NULL);
    CHECK(hub_auth_set_pin(&hub.auth,"482913")==HUB_AUTH_OK);
    CHECK(hub_device_found_paged(&hub,&paged,115200,"Pico bench",1,0));
    hub_session_opened(&hub,0,0x0100007f);
    char line[24580]; unsigned cursor=0; uint8_t loud=0;
    while(fgets(line,sizeof(line),stdin)){
        size_t len=strcspn(line,"\r\n");
        CHECK(len>=1&&(len&1)==1&&(line[0]=='T'||line[0]=='B'));
        uint8_t frame[12288];
        for(size_t i=1;i<len;i+=2){
            const int hi=nybble(line[i]),lo=nybble(line[i+1]);
            CHECK(hi>=0&&lo>=0);frame[(i-1)/2]=(uint8_t)(hi*16+lo);
        }
        io.now_ms+=50;
        if(line[0]=='T')hub_session_text(&hub,0,(const char*)frame,(len-1)/2);
        else hub_session_binary(&hub,0,frame,(len-1)/2);
        while(cursor<io.submission_count){
            const dspi_request_t *q=&io.submissions[cursor].request;
            const uint16_t id=(q->index&0xff00)|q->request;
            if(id==0x0240&&q->is_get)reply(cursor,blob,q->length);
            else if(id==0x0910&&q->is_get){const uint8_t meter[39]={0};reply(cursor,meter,sizeof(meter));}
            else if(id==0x0923&&q->is_get&&q->length==82&&q->value<8){
                uint8_t bands[82]={3,0,0,37};bands[1]=(uint8_t)q->value;
                reply(cursor,bands,sizeof(bands));
            }
            else if(id==0x0730&&q->length==1){
                if(!q->is_get)loud=q->payload[0];
                reply(cursor,&loud,q->is_get?1:0);
            }else{
                const dspi_reply_t rejected={.kind=DSPI_REPLY_ANSWERED,.status=0x13};
                hub_reply(&hub,io.submissions[cursor].tag,&rejected);
            }
            ++cursor;
        }
        for(unsigned i=0;i<io.message_count;++i){
            const fake_message_t *m=&io.messages[i];
            putchar(m->binary?'B':'T');
            for(size_t j=0;j<m->length;++j)printf("%02X",m->data[j]);
            putchar('\n');
        }
        io.message_count=0;
        puts(".");fflush(stdout);
    }
    return 0;
}

int main(int argc,char **argv)
{
    if(argc==2&&!strcmp(argv[1],"--console-peer"))return console_peer();
    hub.io=fake_hub_io_init(&io);
    hub.config.settings.uart_baud=115200;
    hub.config.max_sessions=1;
    hub.sessions[0].id=1;
    hub.sessions[0].role=LINK_ROLE_VIEWER;
    hub.sessions[0].state=HUB_SESSION_OPEN;
    CHECK(!hub_device_found_paged(&hub,&paged,115200,"Desk",2,0));
    CHECK(!hub_device_online(&hub) && io.submission_count==0);
    CHECK(hub_device_found_paged(&hub,&paged,115200,"Desk DSPi",1,0));
    cJSON *json=hub_device_json(&hub);
    CHECK(json && number_is(json,"outputs",8) && number_is(json,"inputs",8) &&
          number_is(json,"wire_version",38) && number_is(json,"fw_beta",3) &&
          number_is(cJSON_GetObjectItemCaseSensitive(json,"protocol"),"major",1));
    CHECK(!strcmp(cJSON_GetObjectItemCaseSensitive(json,"name")->valuestring,"Desk DSPi"));
    cJSON_Delete(json);
    CHECK(command(0,0x0240,5920,0));
    reply(0,blob,5919);
    CHECK(!hub.snapshot.valid && io.submission_count==1);
    hub_snapshot_resume(&hub);
    CHECK(command(1,0x0240,5920,0));
    blob[4]=2; // Wrong layout in an otherwise byte-complete reply.
    reply(1,blob,sizeof(blob));
    CHECK(!hub.snapshot.valid && io.submission_count==2);
    blob[4]=8;
    hub_snapshot_resume(&hub);
    CHECK(command(2,0x0240,5920,0));
    reply(2,blob,sizeof(blob));
    CHECK(command(3,0x0910,39,0));
    const uint8_t meter[39]={0};
    reply(3,meter,38);
    CHECK(!hub.snapshot.valid && hub.snapshot.stale);
    cJSON *req=cJSON_Parse("{\"handle\":0}");
    hub_handle_device_snapshot(&hub,0,5,req);
    CHECK(command(4,0x0240,5920,0));
    reply(4,blob,sizeof(blob));
    CHECK(command(5,0x0910,39,0));
    reply(5,meter,sizeof(meter));
    CHECK(hub.snapshot.valid && hub.snapshot.bulk_length==5920 && hub.snapshot.status_length==39);
    const fake_message_t *m=&io.messages[io.message_count-1];
    json=cJSON_ParseWithLength((const char*)m->data,m->length);
    CHECK(json && number_is(json,"id",5) && number_is(json,"wire_version",38));
    CHECK(strlen(cJSON_GetObjectItemCaseSensitive(json,"bulk_b64")->valuestring)==7896);
    CHECK(strlen(cJSON_GetObjectItemCaseSensitive(json,"status_b64")->valuestring)==52);
    cJSON_Delete(json);
    hub_handle_device_snapshot(&hub,0,6,req);
    CHECK(command(6,0x0910,39,0)); // Fresh meters without re-reading a valid blob.
    dspi_identity_t legacy=paged;
    legacy.platform[2]=0x16;legacy.platform[3]=9;legacy.platform[5]=6;
    hub_device_found(&hub,&legacy,115200); // Same serial, different firmware.
    CHECK(command(7,0x00a0,0,0));
    reply(6,meter,sizeof(meter)); // Late V38 reply cannot complete the legacy snapshot.
    CHECK(!hub.snapshot.valid && hub.snapshot.read_tag==io.submissions[7].tag);
    uint8_t legacyBlob[16]={32,1,17,9,8,12};
    reply(7,legacyBlob,sizeof(legacyBlob));
    CHECK(command(8,0x0050,41,9));
    client_read(0x0910,39);
    CHECK(io.submission_count==9);
    memset(&hub,0,sizeof(hub));
    hub.io=fake_hub_io_init(&io);
    hub.config.settings.uart_baud=115200;
    dspi_identity_t compact=paged;
    compact.platform[0]=0; compact.platform[3]=4;
    CHECK(hub_device_found_paged(&hub,&compact,115200,"",1,0));
    json=hub_device_json(&hub);
    CHECK(json && number_is(json,"inputs",2) && number_is(json,"outputs",4));
    CHECK(!strcmp(cJSON_GetObjectItemCaseSensitive(json,"name")->valuestring,"DSPi ED66"));
    cJSON_Delete(json);
    uint8_t compactBlob[5920]={38,0,6,4,2,12,0x20,0x17};
    CHECK(command(0,0x0240,5920,0));
    reply(0,compactBlob,sizeof(compactBlob));
    CHECK(command(1,0x0910,19,0));
    const uint8_t wrongCount[19]={[18]=3};
    reply(1,wrongCount,19);
    CHECK(!hub.snapshot.valid && hub.snapshot.stale);
    hub.config.max_sessions=1;
    hub.sessions[0].id=1;
    hub.sessions[0].role=LINK_ROLE_VIEWER;
    hub.sessions[0].state=HUB_SESSION_OPEN;
    client_read(0x007f,7);
    CHECK(io.submission_count==2);
    client_read(0x0910,19);
    CHECK(command(2,0x0910,19,0));
    client_poll(0,0x7f,7);
    CHECK(!hub.sessions[0].polls[0].active);
    client_poll(2,0x40,16);
    CHECK(!hub.sessions[0].polls[0].active);
    client_poll(9,0x10,19);
    CHECK(hub.sessions[0].polls[0].active);
    hub_device_lost(&hub);
    io.submission_count=0;
    dspi_identity_t final=paged;
    final.platform[6]=0;
    CHECK(hub_device_found_paged(&hub,&final,115200,"Final DSPi",1,0));
    json=hub_device_json(&hub);
    CHECK(json&&number_is(json,"wire_version",42));
    cJSON_Delete(json);
    uint8_t finalBlob[5692]={42,1,16,8,8,12,0x3c,0x16};
    CHECK(command(0,0x0240,5692,0));
    reply(0,finalBlob,sizeof(finalBlob));
    CHECK(command(1,0x0910,39,0));
    reply(1,meter,sizeof(meter));
    CHECK(hub.snapshot.valid&&hub.snapshot.bulk_length==5692);
    cJSON_Delete(req);
    puts("Link inventory/snapshot: actual hub, V38 and legacy framing, invalid data, cache and stale reply PASS");
    test_hub();
    return check_failure_count() ? 1 : 0;
}
