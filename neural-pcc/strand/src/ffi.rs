//! C ABI used by TNSSRC. One raw buffer becomes one file event.
#![allow(unsafe_code)]

use std::alloc::{alloc, dealloc, Layout};

use crate::{decode, encode, Event, Kind, Profile};

/// `profile`: 0 hot, 1 balanced, 2 cold.
#[no_mangle]
pub extern "C" fn strand_encode(
    input: *const u8,
    len: usize,
    profile: i32,
    out_ptr: *mut *mut u8,
    out_len: *mut usize,
) -> i32 {
    if out_ptr.is_null() || out_len.is_null() || (input.is_null() && len != 0) {
        return -1;
    }
    let data = if len == 0 {
        &[][..]
    } else {
        unsafe { std::slice::from_raw_parts(input, len) }
    };
    let profile = match profile {
        0 => Profile::Hot,
        2 => Profile::Cold,
        _ => Profile::Balanced,
    };
    let event = Event {
        ts_us: 0,
        kind: Kind::File,
        name: String::new(),
        body: data.to_vec(),
    };
    match encode(&[event], profile) {
        Ok(buf) => export_bytes(&buf, out_ptr, out_len),
        Err(_) => -1,
    }
}

#[no_mangle]
pub extern "C" fn strand_decode(
    input: *const u8,
    len: usize,
    out_ptr: *mut *mut u8,
    out_len: *mut usize,
) -> i32 {
    if out_ptr.is_null() || out_len.is_null() || input.is_null() || len == 0 {
        return -1;
    }
    let data = unsafe { std::slice::from_raw_parts(input, len) };
    match decode(data) {
        Ok(events) if events.len() == 1 => export_bytes(&events[0].body, out_ptr, out_len),
        _ => -1,
    }
}

#[no_mangle]
pub extern "C" fn strand_free(ptr: *mut u8, len: usize) {
    if ptr.is_null() {
        return;
    }
    let Some(layout) = layout_for(len) else {
        return;
    };
    unsafe { dealloc(ptr, layout) }
}

fn export_bytes(buf: &[u8], out_ptr: *mut *mut u8, out_len: *mut usize) -> i32 {
    let Some(layout) = layout_for(buf.len()) else {
        return -1;
    };
    let ptr = unsafe { alloc(layout) };
    if ptr.is_null() {
        return -1;
    }
    if !buf.is_empty() {
        unsafe { std::ptr::copy_nonoverlapping(buf.as_ptr(), ptr, buf.len()) }
    }
    unsafe {
        *out_ptr = ptr;
        *out_len = buf.len();
    }
    0
}

fn layout_for(len: usize) -> Option<Layout> {
    Layout::from_size_align(len.max(1), 1).ok()
}
