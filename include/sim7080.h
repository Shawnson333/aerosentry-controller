#pragma once

#include "config.h"
#include <stdint.h>
#include <string.h>

// One outstanding AT transaction. No blocking reads, unsolicited command dispatch,
// credential logging, operator selection or changes to the SIM's stored APN.
class Sim7080 {
public:
    enum class State { Starting, NoReply, WrongModel, SimLocked, Searching, Denied,
                       WrongProfile, Activating, DataDown, DataActive };

    State state() const { return status; }
    const char* description() const {
        switch (status) {
            case State::NoReply: return "Event: E08 MODEM_NO_REPLY - check power, PWRKEY and UART";
            case State::WrongModel: return "Event: E09 MODEM_ID - modem identity not confirmed";
            case State::SimLocked: return "Event: E10 SIM_NOT_READY - SIM not ready";
            case State::Searching: return "SIM7080: waiting for network registration";
            case State::Denied: return "Event: E11 LTE_DENIED - registration denied";
            case State::WrongProfile: return "Event: E12 MODEM_PROFILE - expected Simbase IPv4 profile 0";
            case State::Activating: return "SIM7080: activating data";
            case State::DataDown: return "Event: E13 MODEM_DATA_DOWN - data inactive";
            case State::DataActive: return "SIM7080: data context active (cloud not checked)";
            default: return "SIM7080: starting";
        }
    }

    void checkTimeout(uint32_t now) {
        if (waiting && now - since >= (step == Activate ? SIM7080_ACTIVATE_MS : SIM7080_REPLY_MS))
            fail(now);
    }

    const char* next(uint32_t now) {
        checkTimeout(now);
        if (waiting || now - since < delayMs) return nullptr;
        since = now;
        used = 0;
        overflow = matched = denied = inactive = false;
        waiting = true;
        switch (step) {
            case Probe: return "AT\r";
            case Model: return "AT+CGMM\r";
            case Sim: return "AT+CPIN?\r";
            case Registration: return "AT+CEREG?\r";
            case Profile: return "AT+CNCFG?\r";
            case Context: return "AT+CNACT?\r";
            case Activate: return "AT+CNACT=0,1\r";
        }
        return nullptr;
    }

    void receive(char c, uint32_t now) {
        checkTimeout(now);
        if (c != '\r' && c != '\n') {
            if (c < 32 || c > 126 || used >= sizeof(line) - 1) overflow = true;
            else line[used++] = c;
            return;
        }
        line[used] = 0;
        const bool valid = used && !overflow;
        used = 0;
        overflow = false;
        if (!valid) return;
        if (!strcmp(line, "RDY") || !strcmp(line, "NORMAL POWER DOWN") ||
            !strcmp(line, "+APP PDP: 0,DEACTIVE")) {
            retry(State::DataDown, now, SIM7080_RETRY_MS);
            return;
        }
        if (!waiting) return;
        if (!strcmp(line, "ERROR") || !strncmp(line, "+CME ERROR:", 11)) {
            if (step == Sim) retry(State::SimLocked, now, SIM7080_RETRY_MS);
            else fail(now);
        } else if (!strcmp(line, "OK")) {
            complete(now);
        } else if (step == Model) {
            matched |= !strcmp(line, "SIMCOM_SIM7080") || !strcmp(line, "SIMCOM_SIM7080G");
        } else if (step == Sim) {
            matched |= !strcmp(line, "+CPIN: READY");
        } else if (step == Registration && !strncmp(line, "+CEREG: ", 8)) {
            // The query returns <n>,<stat>[,...]. Ignore one-field notifications.
            if (line[8] >= '0' && line[8] <= '5' && line[9] == ',' &&
                line[10] && (!line[11] || line[11] == ',')) {
                matched = line[10] == '1' || line[10] == '5';
                denied = line[10] == '3';
            }
        } else if (step == Profile) {
            static constexpr char expected[] = "+CNCFG: 0,1,\"simbase\"";
            const size_t n = sizeof(expected) - 1;
            matched |= !strncmp(line, expected, n) && (!line[n] || line[n] == ',');
        } else if (step == Context) {
            inactive |= !strncmp(line, "+CNACT: 0,0,", 12);
            matched |= !strncmp(line, "+CNACT: 0,1,", 12);
        }
    }

private:
    enum Step { Probe, Model, Sim, Registration, Profile, Context, Activate };
    Step step = Probe;
    State status = State::Starting;
    uint32_t since = 0, delayMs = 0;
    char line[160] = {};
    size_t used = 0;
    bool overflow = false, waiting = false, matched = false, denied = false, inactive = false;
    bool attempted = false;

    void retry(State result, uint32_t now, uint32_t delay) {
        status = result;
        waiting = attempted = false;
        step = Probe;
        since = now;
        delayMs = delay;
    }

    void fail(uint32_t now) {
        if (attempted || step == Activate) retry(State::DataDown, now, SIM7080_BACKOFF_MS);
        else retry(State::NoReply, now, SIM7080_RETRY_MS);
    }

    void complete(uint32_t now) {
        waiting = false;
        since = now;
        delayMs = 0;
        switch (step) {
            case Probe: step = Model; break;
            case Model:
                if (matched) step = Sim;
                else retry(State::WrongModel, now, SIM7080_RETRY_MS);
                break;
            case Sim:
                if (matched) step = Registration;
                else retry(State::SimLocked, now, SIM7080_RETRY_MS);
                break;
            case Registration:
                if (matched) step = Profile;
                else retry(denied ? State::Denied : State::Searching, now, SIM7080_RETRY_MS);
                break;
            case Profile:
                if (matched) step = Context;
                else retry(State::WrongProfile, now, SIM7080_HEALTH_MS);
                break;
            case Context:
                if (matched && !inactive) retry(State::DataActive, now, SIM7080_HEALTH_MS);
                else if (inactive && !matched && !attempted) {
                    status = State::Activating;
                    step = Activate;
                } else retry(State::DataDown, now, SIM7080_BACKOFF_MS);
                break;
            case Activate:
                attempted = true;
                step = Context;
                delayMs = SIM7080_REPLY_MS; // OK is acceptance, verify the actual context.
                break;
        }
    }
};
