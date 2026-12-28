/*
 * Copyright (c) 2026, Simon Wagner
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Compiles functions on background threads before their first call, so that the main thread finds their code instead of
//! stopping to parse and compile them.
//!
//! Only the functions that code creates which runs or is about to run are compiled: those at the top level of a program
//! that compiled off the main thread, and those inside a function that the main thread asked the code of. Code that
//! nothing has asked for after a while is dropped again.

use std::collections::VecDeque;
use std::sync::{Arc, Condvar, Mutex, Once, Weak};
use std::time::{Duration, Instant};

use libjs_parser::base::{DEFAULT_STACK_BUDGET, stack_limit_for_budget};

use crate::bytecode::executable_data::ExecutableData;
use crate::compile::FunctionPayload;

const THREAD_COUNT: usize = 2;
const STACK_SIZE: usize = 8 * 1024 * 1024;
/// How long code waits for a first call.
const UNUSED_CODE_LIFETIME: Duration = Duration::from_secs(10);

static STATE: Mutex<State> = Mutex::new(State {
    waiting: VecDeque::new(),
    compiled: VecDeque::new(),
});
static WORK_ARRIVED: Condvar = Condvar::new();

struct State {
    waiting: VecDeque<Weak<FunctionPayload>>,
    /// What compiled when, the oldest first.
    compiled: VecDeque<(Instant, Weak<FunctionPayload>)>,
}

/// Compiles the functions that `executable` creates in the background, before those that wait already.
pub fn compile_functions_of(executable: &ExecutableData) {
    static START_THREADS: Once = Once::new();

    if executable.shared_function_data.is_empty() {
        return;
    }
    START_THREADS.call_once(|| {
        for _ in 0..THREAD_COUNT {
            // NB: Without the threads, functions compile when they are first called.
            let _ = std::thread::Builder::new()
                .name("JS compile".into())
                .stack_size(STACK_SIZE)
                .spawn(run);
        }
    });

    let mut state = STATE.lock().expect("nothing panics with the state");
    for pending in executable.shared_function_data.iter().rev() {
        state.waiting.push_front(Arc::downgrade(&pending.description.payload));
    }
    drop(state);
    WORK_ARRIVED.notify_all();
}

fn run() {
    let stack_limit = stack_limit_for_budget(DEFAULT_STACK_BUDGET);
    loop {
        // NB: The payload may be the last owner of its script, so it must not drop with the state locked.
        match next_job() {
            Job::Compile(payload) => {
                let Some(payload) = payload.upgrade() else {
                    continue;
                };
                if payload.compile_ahead(stack_limit) {
                    let mut state = STATE.lock().expect("nothing panics with the state");
                    state.compiled.push_back((Instant::now(), Arc::downgrade(&payload)));
                }
            }
            Job::DropIfUnused(payload) => {
                if let Some(payload) = payload.upgrade() {
                    payload.drop_unused_code_compiled_ahead();
                }
            }
        }
    }
}

enum Job {
    Compile(Weak<FunctionPayload>),
    DropIfUnused(Weak<FunctionPayload>),
}

fn next_job() -> Job {
    let mut state = STATE.lock().expect("nothing panics with the state");
    loop {
        if let Some(payload) = state.waiting.pop_front() {
            return Job::Compile(payload);
        }
        let Some((compiled_at, _)) = state.compiled.front() else {
            state = WORK_ARRIVED.wait(state).expect("nothing panics with the state");
            continue;
        };
        let remaining = UNUSED_CODE_LIFETIME.saturating_sub(compiled_at.elapsed());
        if remaining.is_zero() {
            let (_, payload) = state.compiled.pop_front().expect("there is a first entry");
            return Job::DropIfUnused(payload);
        }
        state = WORK_ARRIVED
            .wait_timeout(state, remaining)
            .expect("nothing panics with the state")
            .0;
    }
}
