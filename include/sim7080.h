#pragma once

#include "config.h"
#include "network_settings.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>

// One outstanding AT transaction. No blocking reads, unsolicited command dispatch,
// credential logging, operator selection or writes to the SIM. Recover a factory-empty profile 0 or apply a local APN edit.
class Sim7080 {
public:
    enum class State { Starting, NoReply, WrongModel, SimLocked, Searching, Denied,
                       WrongProfile, Activating, DataDown, DataActive, Standby };

    bool ready = false;
    char carrier[24] = {};
    int8_t signalDbm = 0;

    // Finish outstanding transactions before changing direction. A populated profile
    // can only be replaced by an explicit local APN edit.
    void configure(bool enable, const NetworkSettings& s, bool editApn) {
        if (!s.valid()) return;
        detailed = true;
        economy = s.economy;
        if (strcmp(apn, s.apn) || wanted != enable || editApn) {
            if (strcmp(apn, s.apn)) allowWrite = false;
            allowWrite |= editApn;
            strcpy(apn, s.apn);
            wanted = enable;
            restart = true;
        }
    }

    State state() const { return status; }
    const char* description() const {
        switch (status) {
            case State::NoReply: return "Event: E08 MODEM_NO_REPLY - check power, PWRKEY and UART";
            case State::WrongModel: return "Event: E09 MODEM_ID - modem identity not confirmed";
            case State::SimLocked: return "Event: E10 SIM_NOT_READY - SIM not ready";
            case State::Searching: return "SIM7080: waiting for network registration";
            case State::Denied: return "Event: E11 LTE_DENIED - registration denied";
            case State::WrongProfile: return "Event: E12 MODEM_PROFILE - check IPv4 APN on profile 0";
            case State::Standby: return "Data off (modem powered)";
            case State::Activating: return "SIM7080: activating data";
            case State::DataDown: return "Event: E13 MODEM_DATA_DOWN - data inactive";
            case State::DataActive: return "SIM7080: data context active (cloud not checked)";
            default: return "SIM7080: starting";
        }
    }

    void checkTimeout(uint32_t now) {
        if (waiting && now - since >= (step == Activate || step == Deactivate ? SIM7080_ACTIVATE_MS : SIM7080_REPLY_MS))
            fail(now);
    }

    const char* next(uint32_t now) {
        checkTimeout(now);
        if (!waiting && restart) {
            retry(State::Starting, now, 0);
            restart = false;
        }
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
            case Operator: return "AT+COPS?\r";
            case Signal: return "AT+CSQ\r";
            case WriteProfile:
                allowWrite = false;
                snprintf(command, sizeof(command), "AT+CNCFG=0,1,\"%s\"\r", apn);
                return command;
            case Deactivate: return "AT+CNACT=0,0\r";
            case Profile:
                blank = seenProfile = duplicateProfile = false;
                return "AT+CNCFG?\r";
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
        if (!strcmp(line, "+APP PDP: 0,DEACTIVE") && (!wanted || step == Deactivate)) return;
        if (!strcmp(line, "RDY") || !strcmp(line, "NORMAL POWER DOWN") ||
            !strcmp(line, "+APP PDP: 0,DEACTIVE")) {
            retry(State::DataDown, now, SIM7080_RETRY_MS);
            return;
        }
        if (!waiting) return;
        if (!strcmp(line, "ERROR") || !strncmp(line, "+CME ERROR:", 11)) {
            if (step == Operator || step == Signal) complete(now);
            else if (step == Sim) retry(State::SimLocked, now, SIM7080_RETRY_MS);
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
        } else if (step == Operator && !strncmp(line, "+COPS: ", 7)) {
            const char* start = strchr(line, '"');
            const char* end = start ? strchr(start + 1, '"') : nullptr;
            if (end && end-start <= (int)sizeof(carrier)) {
                memcpy(carrier, start+1, end-start-1);
                carrier[end-start-1] = 0;
            }
        } else if (step == Signal && !strncmp(line, "+CSQ: ", 6)) {
            int rssi;
            if (sscanf(line+6, "%d", &rssi) == 1 && rssi >= 0 && rssi <= 31)
                signalDbm = -113 + 2*rssi;
        } else if (step == Profile) {
            if (strncmp(line, "+CNCFG: 0,", 10)) return;
            duplicateProfile |= seenProfile;
            seenProfile = true;
            // SIM7080 returns empty user/password and auth fields after power loss.
            blank = !strcmp(line, "+CNCFG: 0,0,\"\",\"\",\"\",0") ||
                    !strcmp(line, "+CNCFG: 0,0,\"\"");
            char expected[88];
            const size_t n = snprintf(expected, sizeof(expected), "+CNCFG: 0,1,\"%s\"", apn);
            matched |= !strncmp(line, expected, n) && (!line[n] || line[n] == ',');
        } else if (step == Context) {
            inactive |= !strncmp(line, "+CNACT: 0,0,", 12);
            matched |= !strncmp(line, "+CNACT: 0,1,", 12);
        }
    }

private:
    enum Step { Probe, Model, Sim, Registration, Profile, Context, Activate, Deactivate,
                Operator, Signal, WriteProfile };
    bool wanted = true, detailed = false, economy = false, allowWrite = false, restart = false;
    bool changingProfile = false, verifying = false;
    bool blank = false, seenProfile = false, duplicateProfile = false;
    char apn[APN_CAPACITY] = "simbase", command[88] = {};
    uint32_t healthMs() const { return economy ? SIM7080_HEALTH_MS * 3 : SIM7080_HEALTH_MS; }
    Step step = Probe;
    State status = State::Starting;
    uint32_t since = 0, delayMs = 0;
    char line[160] = {};
    size_t used = 0;
    bool overflow = false, waiting = false, matched = false, denied = false, inactive = false;
    bool attempted = false;

    void retry(State result, uint32_t now, uint32_t delay) {
        if (result != State::DataActive && result != State::Standby) {
            signalDbm = 0;
            carrier[0] = 0;
            ready = result == State::Searching || result == State::Denied || result == State::WrongProfile;
        }
        changingProfile = verifying = false;
        status = result;
        waiting = attempted = false;
        step = Probe;
        since = now;
        delayMs = delay;
    }

    void fail(uint32_t now) {
        if (attempted || step == Activate || step == Deactivate) retry(State::DataDown, now, SIM7080_BACKOFF_MS);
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
                ready = matched;
                if (matched) step = wanted ? Registration : Context;
                else retry(State::SimLocked, now, SIM7080_RETRY_MS);
                break;
            case Registration:
                if (matched) {
                    carrier[0] = 0;
                    signalDbm = 0;
                    step = detailed ? Operator : Profile;
                }
                else retry(denied ? State::Denied : State::Searching, now, SIM7080_RETRY_MS);
                break;
            case Operator: step = Signal; break;
            case Signal: step = Profile; break;
            case WriteProfile:
                changingProfile = attempted = false;
                verifying = true;
                step = Profile;
                break;
            case Profile:
                if (!seenProfile || duplicateProfile || (verifying && !matched)) {
                    retry(State::WrongProfile, now, SIM7080_HEALTH_MS);
                } else if (matched) {
                    allowWrite = verifying = false;
                    if (wanted) step = Context;
                    else retry(State::Standby, now, healthMs());
                } else if (allowWrite || blank) {
                    changingProfile = true;
                    // Off has already verified an inactive context before querying the APN.
                    step = wanted ? Context : WriteProfile;
                } else retry(State::WrongProfile, now, SIM7080_HEALTH_MS);
                break;
            case Context:
                if (!wanted || changingProfile) {
                    if (inactive && !matched) {
                        if (changingProfile) step = WriteProfile;
                        else step = Profile;
                    } else if (matched && !inactive && !attempted && (!wanted || allowWrite)) {
                        step = Deactivate;
                    } else if (matched && wanted && changingProfile) {
                        retry(State::WrongProfile, now, SIM7080_HEALTH_MS);
                    }
                    else retry(State::DataDown, now, SIM7080_BACKOFF_MS);
                } else if (matched && !inactive) retry(State::DataActive, now, healthMs());
                else if (inactive && !matched && !attempted) {
                    status = State::Activating;
                    step = Activate;
                } else retry(State::DataDown, now, SIM7080_BACKOFF_MS);
                break;
            case Deactivate:
            case Activate:
                attempted = true;
                step = Context;
                delayMs = SIM7080_REPLY_MS; // OK is acceptance, verify the actual context.
                break;
        }
    }
};
