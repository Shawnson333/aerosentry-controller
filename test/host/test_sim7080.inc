#include "sim7080.h"

static void testSim7080() {
    reset("SIM7080: unpowered modem, delayed replies, registration and context recovery");
    Sim7080 m;
    using State = Sim7080::State;
    uint32_t now = UINT32_MAX - 50;
    auto rx = [&](const char* text) {
        while (*text) m.receive(*text++, now);
    };
    auto exchange = [&](const char* expected, const char* reply) {
        const char* cmd = m.next(now);
        EXPECT(cmd && !strcmp(cmd, expected), "expected %s, got %s", expected, cmd ? cmd : "(none)");
        EXPECT(!m.next(now), "two outstanding commands");
        rx(reply);
    };
    auto boot = [&]() {
        exchange("AT\r", "AT\r\r\nOK\r\n");
        exchange("AT+CGMM\r", "SIMCOM_SIM7080\r\nOK\r\n");
        exchange("AT+CPIN?\r", "+CPIN: READY\r\nOK\r\n");
    };
    auto registered = [&]() {
        boot();
        exchange("AT+CEREG?\r", "+CEREG: 0,5\r\nOK\r\n");
        exchange("AT+CNCFG?\r", "+CNCFG: 0,1,\"simbase\"\r\n+CNCFG: 1,0,\"\"\r\nOK\r\n");
    };
    exchange("AT\r", "");
    now += SIM7080_REPLY_MS;
    rx("OK\r\n");
    EXPECT(m.state() == State::NoReply && !m.next(now), "late OK accepted across rollover");
    now += SIM7080_RETRY_MS;
    boot();
    exchange("AT+CEREG?\r", "+CEREG: 0,3\r\nOK\r\n");
    EXPECT(m.state() == State::Denied && !m.next(now), "activated on denied registration");
    now += SIM7080_RETRY_MS;
    boot();
    exchange("AT+CEREG?\r", "+CEREG: 2,1,\"1234\"\r\nOK\r\n");
    exchange("AT+CNCFG?\r", "+CNCFG: 0,1,\"other\"\r\nOK\r\n");
    EXPECT(m.state() == State::WrongProfile && !m.next(now), "wrong profile accepted");
    now += SIM7080_HEALTH_MS;
    registered();
    exchange("AT+CNACT?\r", "+CNACT: 0,0,\"0.0.0.0\"\r\n+CNACT: 1,1,\"10.0.0.1\"\r\nOK\r\n");
    exchange("AT+CNACT=0,1\r", "OK\r\n+APP PDP: 0,ACTIVE\r\n");
    EXPECT(!m.next(now) && m.state() == State::Activating, "did not wait for verification");
    now += SIM7080_REPLY_MS;
    exchange("AT+CNACT?\r", "+CNACT: 0,1,\"10.0.0.1\"\r\nOK\r\n");
    EXPECT(m.state() == State::DataActive && !m.next(now), "context not active");
    rx("+APP PDP: 0,DEACTIVE\r\n");
    EXPECT(m.state() == State::DataDown, "missed unsolicited loss");
    now += SIM7080_RETRY_MS;
    registered();
    exchange("AT+CNACT?\r", "+CNACT: 0,0,\"0.0.0.0\"\r\nOK\r\n");
    exchange("AT+CNACT=0,1\r", "ERROR\r\n");
    now += SIM7080_BACKOFF_MS - 1;
    EXPECT(!m.next(now), "activation retry too early");
    ++now;
    registered();
    exchange("AT+CNACT?\r", "+CNACT: 0,1,\"10.0.0.1\"\r\nOK\r\n");
    EXPECT(m.state() == State::DataActive && !m.next(now), "failed to reuse active context");

    NetworkSettings settings;
    m.configure(false, settings, false);
    boot();
    exchange("AT+CNACT?\r", "+CNACT: 0,1,\"10.0.0.1\"\r\nOK\r\n");
    exchange("AT+CNACT=0,0\r", "OK\r\n+APP PDP: 0,DEACTIVE\r\n");
    now += SIM7080_REPLY_MS;
    exchange("AT+CNACT?\r", "+CNACT: 0,0,\"0.0.0.0\"\r\nOK\r\n");
    exchange("AT+CNCFG?\r", "+CNCFG: 0,0,\"\",\"\",\"\",0\r\nOK\r\n");
    exchange("AT+CNCFG=0,1,\"simbase\"\r", "OK\r\n");
    exchange("AT+CNCFG?\r", "+CNCFG: 0,1,\"simbase\",\"\",\"\",0\r\nOK\r\n");
    EXPECT(m.state() == State::Standby && !m.next(now), "data not disabled");
    now += SIM7080_HEALTH_MS * 3;
    boot();
    exchange("AT+CNACT?\r", "+CNACT: 0,0,\"0.0.0.0\"\r\nOK\r\n");
    exchange("AT+CNCFG?\r", "+CNCFG: 0,0,\"\"\r\nOK\r\n");
    exchange("AT+CNCFG=0,1,\"simbase\"\r", "OK\r\n");
    exchange("AT+CNCFG?\r", "+CNCFG: 0,0,\"\"\r\nOK\r\n");
    EXPECT(m.state() == State::WrongProfile && !m.next(now), "unverified restore accepted");
    now += SIM7080_HEALTH_MS;
    boot();
    exchange("AT+CNACT?\r", "+CNACT: 0,0,\"0.0.0.0\"\r\nOK\r\n");
    exchange("AT+CNCFG?\r", "+CNCFG: 1,0,\"\"\r\nOK\r\n");
    EXPECT(m.state() == State::WrongProfile && !m.next(now), "missing profile treated as empty");
    strcpy(settings.apn, "iot.test");
    m.configure(true, settings, true);
    boot();
    exchange("AT+CEREG?\r", "+CEREG: 0,5\r\nOK\r\n");
    exchange("AT+COPS?\r", "+COPS: 1,2,\"310410\",7\r\nOK\r\n");
    exchange("AT+CSQ\r", "+CSQ: 15,99\r\nOK\r\n");
    exchange("AT+CNCFG?\r", "+CNCFG: 0,1,\"simbase\"\r\nOK\r\n");
    exchange("AT+CNACT?\r", "+CNACT: 0,0,\"0.0.0.0\"\r\nOK\r\n");
    exchange("AT+CNCFG=0,1,\"iot.test\"\r", "OK\r\n");
    exchange("AT+CNCFG?\r", "+CNCFG: 0,1,\"iot.test\"\r\nOK\r\n");
    exchange("AT+CNACT?\r", "+CNACT: 0,1,\"10.0.0.1\"\r\nOK\r\n");
    EXPECT(m.state() == State::DataActive && m.ready && m.signalDbm == -83 &&
           !strcmp(m.carrier,"310410"), "modem report incorrect");
}
