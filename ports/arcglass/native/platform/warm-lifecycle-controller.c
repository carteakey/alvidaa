#include "warm-lifecycle-controller.h"

#include <string.h>

static int same_name(const ag_csp_register_name *a,
                     const ag_csp_register_name *b) {
    return a->length == b->length &&
           !memcmp(a->bytes, b->bytes, a->length);
}

static ag_warm_action_kind ready_action(ag_warm_phase phase);

static int phase_valid(const ag_warm_controller *c) {
    uint32_t ticket = 0;
    if (c->phase == AG_WARM_EXIT_REQUIRED_UNREGISTER_UNCONFIRMED)
        return c->failure != AG_WARM_FAILURE_NONE && c->final_status_consumed &&
               c->warm_status_consumed && c->final_fresh_offered && c->stop_requested &&
               !c->pending_ticket && !c->producer_enabled;
    if (c->phase == AG_WARM_EARLY_UNKNOWN ||
        c->phase == AG_WARM_PRIORITY_RELEASE_UNKNOWN)
        return c->failure != AG_WARM_FAILURE_NONE && !c->pending_ticket &&
               !c->producer_enabled &&
               (c->home_offered == (c->phase == AG_WARM_PRIORITY_RELEASE_UNKNOWN));
    if (c->failure != AG_WARM_FAILURE_NONE) return 0;
    switch (c->phase) {
    case AG_WARM_READY_PRIME: ticket = 1; break;
    case AG_WARM_WAIT_PRIME:
    case AG_WARM_READY_TAIL_BARRIER: ticket = 2; break;
    case AG_WARM_WAIT_TAIL_BARRIER:
    case AG_WARM_READY_FLAG: ticket = 3; break;
    case AG_WARM_WAIT_FLAG:
    case AG_WARM_READY_WARM_STATUS: ticket = 4; break;
    case AG_WARM_WAIT_WARM_STATUS:
    case AG_WARM_READY_WARM_UNREGISTER: ticket = 5; break;
    case AG_WARM_READY_FRESH: ticket = 6; break;
    case AG_WARM_WAIT_FRESH:
    case AG_WARM_READY_WATCH_BARRIER: ticket = 7; break;
    case AG_WARM_WAIT_WATCH_BARRIER:
    case AG_WARM_PREPARED:
    case AG_WARM_READY_HOME_REQUEST: ticket = 8; break;
    case AG_WARM_HOME_REQUEST_SUBMITTED: ticket = 9; break;
    case AG_WARM_READY_CLEAR: ticket = c->home_offered ? 9 : 8; break;
    case AG_WARM_READY_FINAL_STATUS: ticket = c->home_offered ? 10 : 9; break;
    case AG_WARM_WAIT_FINAL_STATUS:
    case AG_WARM_PRIORITY_RELEASE_CONFIRMED: ticket = c->home_offered ? 11 : 10; break;
    case AG_WARM_EXIT_REQUIRED: ticket = c->home_offered ? 12 : 11; break;
    default: return 0;
    }
    if (c->next_ticket != ticket + (c->pending_ticket != 0) ||
        c->warm_status_consumed != (c->phase >= AG_WARM_READY_WARM_UNREGISTER) ||
        c->final_fresh_offered !=
            (c->phase >= AG_WARM_WAIT_FRESH ||
             (c->phase == AG_WARM_READY_FRESH && c->pending_ticket)) ||
        c->final_status_consumed != (c->phase >= AG_WARM_PRIORITY_RELEASE_CONFIRMED) ||
        c->producer_enabled != (c->phase == AG_WARM_HOME_REQUEST_SUBMITTED)) return 0;
    if (c->phase <= AG_WARM_PREPARED && (c->home_offered || c->stop_requested)) return 0;
    if (c->phase == AG_WARM_READY_HOME_REQUEST) {
        if (c->home_offered != (c->pending_ticket != 0) ||
            (c->stop_requested && !c->pending_ticket)) return 0;
    } else if (c->phase == AG_WARM_HOME_REQUEST_SUBMITTED) {
        if (!c->home_offered || c->stop_requested) return 0;
    } else if (c->phase >= AG_WARM_READY_CLEAR && !c->stop_requested) return 0;
    return !c->saw_register_ok && !c->saw_running;
}

static int valid(const ag_warm_controller *c, uint64_t epoch) {
    ag_csp_register_request r;
    return c && epoch && c->session_epoch == epoch &&
           c->phase >= AG_WARM_READY_PRIME && c->phase <= AG_WARM_PRIORITY_RELEASE_UNKNOWN &&
           c->failure >= AG_WARM_FAILURE_NONE && c->failure <= AG_WARM_FAILURE_UNEXPECTED_EVENT &&
           c->next_ticket && c->next_ticket <= 12u &&
           c->pending_action <= AG_WARM_ACTION_UNREGISTER_FINAL &&
           ((c->pending_ticket == 0) == (c->pending_action == 0)) &&
           (!c->pending_ticket || c->pending_ticket + 1u == c->next_ticket) &&
           (!c->pending_ticket || c->pending_action == ready_action(c->phase)) &&
           c->saw_register_ok <= 1 && c->saw_running <= 1 &&
           c->warm_status_consumed <= 1 && c->final_fresh_offered <= 1 &&
           c->final_status_consumed <= 1 && c->home_offered <= 1 &&
           c->producer_enabled <= 1 && c->stop_requested <= 1 &&
           (!c->producer_enabled ||
             (c->phase == AG_WARM_HOME_REQUEST_SUBMITTED && c->home_offered &&
              !c->stop_requested)) &&
           (!c->home_offered || (c->warm_status_consumed && c->final_fresh_offered)) &&
           phase_valid(c) &&
           ag_csp_supervised_register_request_make(&r, c->application.bytes,
                                                    c->application.length) &&
           same_name(&r.application, &c->application) &&
           !memcmp(r.application.bytes, c->application.bytes,
                   sizeof(c->application.bytes));
}

static int terminal(ag_warm_phase phase) {
    return phase == AG_WARM_EARLY_UNKNOWN || phase == AG_WARM_PRIORITY_RELEASE_UNKNOWN ||
           phase == AG_WARM_EXIT_REQUIRED ||
           phase == AG_WARM_EXIT_REQUIRED_UNREGISTER_UNCONFIRMED;
}

static void unknown(ag_warm_controller *c, ag_warm_failure why) {
    c->phase = c->final_status_consumed ? AG_WARM_EXIT_REQUIRED_UNREGISTER_UNCONFIRMED :
               c->home_offered ? AG_WARM_PRIORITY_RELEASE_UNKNOWN : AG_WARM_EARLY_UNKNOWN;
    c->failure = why;
    c->pending_ticket = 0;
    c->pending_action = 0;
    c->producer_enabled = 0;
}

int ag_warm_init(ag_warm_controller *out, const void *name,
                 size_t length, uint64_t epoch) {
    ag_csp_register_request r;
    ag_warm_controller c;
    if (!out || !epoch ||
        !ag_csp_supervised_register_request_make(&r, name, length)) return 0;
    memset(&c, 0, sizeof(c));
    c.application = r.application;
    c.session_epoch = epoch;
    c.phase = AG_WARM_READY_PRIME;
    c.next_ticket = 1;
    *out = c;
    return 1;
}
int ag_warm_init_prearmed(ag_warm_controller *out,const void *name,size_t length,uint64_t epoch){
    ag_warm_controller c;
    if(!out||!ag_warm_init(&c,name,length,epoch))return 0;
    c.phase=AG_WARM_READY_FRESH;c.next_ticket=6;c.warm_status_consumed=1;
    if(!valid(&c,epoch))return 0;
    *out=c;return 1;
}

static ag_warm_action_kind ready_action(ag_warm_phase phase) {
    switch (phase) {
    case AG_WARM_READY_PRIME:
    case AG_WARM_READY_TAIL_BARRIER: return AG_WARM_ACTION_REGISTER_ZERO;
    case AG_WARM_READY_FLAG:
    case AG_WARM_READY_FRESH:
    case AG_WARM_READY_WATCH_BARRIER: return AG_WARM_ACTION_REGISTER_ONE;
    case AG_WARM_READY_WARM_STATUS: return AG_WARM_ACTION_STATUS_WARM;
    case AG_WARM_READY_WARM_UNREGISTER: return AG_WARM_ACTION_UNREGISTER_WARM;
    case AG_WARM_READY_HOME_REQUEST: return AG_WARM_ACTION_REQUEST_HOME;
    case AG_WARM_READY_CLEAR: return AG_WARM_ACTION_CLEAR_HOME;
    case AG_WARM_READY_FINAL_STATUS: return AG_WARM_ACTION_STATUS_FINAL;
    case AG_WARM_PRIORITY_RELEASE_CONFIRMED: return AG_WARM_ACTION_UNREGISTER_FINAL;
    default: return 0;
    }
}

int ag_warm_next_action(ag_warm_controller *c, uint64_t epoch,
                        ag_warm_action *out) {
    ag_warm_action a;
    if (!out || !valid(c, epoch) || c->pending_ticket) return 0;
    ag_warm_action_kind kind = ready_action(c->phase);
    if (!kind || c->next_ticket >= 12u) return 0;
    memset(&a, 0, sizeof(a));
    a.session_epoch = epoch;
    a.ticket = c->next_ticket;
    a.kind = kind;
    a.application = c->application;
    a.register_flag = kind == AG_WARM_ACTION_REGISTER_ONE;
    c->pending_ticket = c->next_ticket++;
    c->pending_action = kind;
    /* Once offered, the caller may already have attempted the send. Its later
     * failure cannot be relabeled EARLY_UNKNOWN merely from a local return. */
    if (c->phase == AG_WARM_READY_FRESH) c->final_fresh_offered = 1;
    if (c->phase == AG_WARM_READY_HOME_REQUEST) c->home_offered = 1;
    *out = a;
    return 1;
}

int ag_warm_send_completed(ag_warm_controller *c, uint64_t epoch,
                           uint32_t ticket, int completed) {
    if (!valid(c, epoch) || !ticket || c->pending_ticket != ticket ||
        (completed != 0 && completed != 1)) return 0;
    if (!completed) { unknown(c, AG_WARM_FAILURE_SEND); return 1; }
    switch (c->phase) {
    case AG_WARM_READY_PRIME: c->phase = AG_WARM_WAIT_PRIME; break;
    case AG_WARM_READY_TAIL_BARRIER: c->phase = AG_WARM_WAIT_TAIL_BARRIER; break;
    case AG_WARM_READY_FLAG: c->phase = AG_WARM_WAIT_FLAG; break;
    case AG_WARM_READY_WARM_STATUS: c->phase = AG_WARM_WAIT_WARM_STATUS; break;
    case AG_WARM_READY_WARM_UNREGISTER: c->phase = AG_WARM_READY_FRESH; break;
    case AG_WARM_READY_FRESH: c->phase = AG_WARM_WAIT_FRESH; break;
    case AG_WARM_READY_WATCH_BARRIER: c->phase = AG_WARM_WAIT_WATCH_BARRIER; break;
    case AG_WARM_READY_HOME_REQUEST:
        c->producer_enabled = !c->stop_requested;
        c->phase = c->stop_requested ? AG_WARM_READY_CLEAR : AG_WARM_HOME_REQUEST_SUBMITTED;
        break;
    case AG_WARM_READY_CLEAR: c->phase = AG_WARM_READY_FINAL_STATUS; break;
    case AG_WARM_READY_FINAL_STATUS: c->phase = AG_WARM_WAIT_FINAL_STATUS; break;
    case AG_WARM_PRIORITY_RELEASE_CONFIRMED: c->phase = AG_WARM_EXIT_REQUIRED; break;
    default: return 0;
    }
    c->pending_ticket = 0;
    c->pending_action = 0;
    c->saw_register_ok = 0;
    c->saw_running = 0;
    return 1;
}

int ag_warm_on_admission(ag_warm_controller *c, uint64_t epoch,
                         const ag_csp_admission_view *view) {
    ag_csp_owned_admission owned;
    if (!valid(c, epoch) || c->pending_ticket || terminal(c->phase) ||
        ag_csp_admission_copy(&owned, &c->application, view) !=
            AG_CSP_ADMISSION_ACCEPTED) return 0;
    if ((c->phase != AG_WARM_WAIT_PRIME && c->phase != AG_WARM_WAIT_TAIL_BARRIER &&
         c->phase != AG_WARM_WAIT_FLAG && c->phase != AG_WARM_WAIT_FRESH &&
         c->phase != AG_WARM_WAIT_WATCH_BARRIER) || c->saw_register_ok) {
        unknown(c, AG_WARM_FAILURE_UNEXPECTED_EVENT);
        return 1;
    }
    if (c->phase == AG_WARM_WAIT_TAIL_BARRIER) c->phase = AG_WARM_READY_FLAG;
    else if (c->phase == AG_WARM_WAIT_FLAG) c->phase = AG_WARM_READY_WARM_STATUS;
    else if (c->phase == AG_WARM_WAIT_WATCH_BARRIER) c->phase = AG_WARM_PREPARED;
    else c->phase = c->phase == AG_WARM_WAIT_PRIME ?
                    AG_WARM_READY_TAIL_BARRIER : AG_WARM_READY_WATCH_BARRIER;
    return 1;
}

int ag_warm_on_running(ag_warm_controller *c, uint64_t epoch,
                       const ag_csp_running_view *view) {
    ag_csp_owned_running owned;
    if (!valid(c, epoch) || c->pending_ticket || terminal(c->phase) ||
        !ag_csp_running_copy(&owned, &c->application, view)) return 0;
    if (owned.argument.length) {
        unknown(c, AG_WARM_FAILURE_RUNNING_ARGUMENT);
        return 1;
    }
    /* An independently started generic proxy has an empty active-app member
     * at +0x70. Its registration observer calls callAppRunning with that member,
     * so an own OnRunning is not guaranteed. Only the subsequent same-name
     * register ACK witnesses completion of the preceding async admission tail.
     * An optional empty-argument OnRunning provides no state transition. */
    return 1;
}

int ag_warm_on_status(ag_warm_controller *c, uint64_t epoch,
                      const ag_csp_status_reply_view *view) {
    ag_csp_owned_status owned;
    if (!valid(c, epoch) || c->pending_ticket || terminal(c->phase) ||
        !ag_csp_status_reply_copy(&owned, &c->application, view)) return 0;
    if (c->phase != AG_WARM_WAIT_WARM_STATUS && c->phase != AG_WARM_WAIT_FINAL_STATUS) {
        unknown(c, AG_WARM_FAILURE_UNEXPECTED_EVENT);
        return 1;
    }
    if (c->phase == AG_WARM_WAIT_WARM_STATUS) {
        c->warm_status_consumed = 1;
        c->phase = AG_WARM_READY_WARM_UNREGISTER;
    } else {
        c->final_status_consumed = 1;
        c->phase = AG_WARM_PRIORITY_RELEASE_CONFIRMED;
    }
    return 1;
}

int ag_warm_begin_home(ag_warm_controller *c, uint64_t epoch) {
    if (!valid(c, epoch) || c->pending_ticket ||
        c->phase != AG_WARM_PREPARED) return 0;
    c->phase = AG_WARM_READY_HOME_REQUEST;
    return 1;
}

int ag_warm_stop(ag_warm_controller *c, uint64_t epoch) {
    if (!valid(c, epoch) || c->stop_requested ||
        (c->phase != AG_WARM_PREPARED && c->phase != AG_WARM_READY_HOME_REQUEST &&
         c->phase != AG_WARM_HOME_REQUEST_SUBMITTED)) return 0;
    c->stop_requested = 1;
    c->producer_enabled = 0;
    if (!c->pending_ticket) c->phase = AG_WARM_READY_CLEAR;
    return 1;
}

int ag_warm_fail(ag_warm_controller *c, uint64_t epoch, ag_warm_failure failure) {
    if (!valid(c, epoch) || terminal(c->phase) ||
        failure < AG_WARM_FAILURE_SEND || failure > AG_WARM_FAILURE_UNEXPECTED_EVENT) return 0;
    unknown(c, failure);
    return 1;
}
