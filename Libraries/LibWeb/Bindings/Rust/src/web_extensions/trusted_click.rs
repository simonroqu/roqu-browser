/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! personal: `ladybirdTrustedClick(element)` for Roqu's user scripts, see LibWeb/Page/UserScripts.cpp.

use core::ffi::c_void;

use libjs_rust::api::{Attribute, NativeFunction, Object, PropertyAttributes, PropertyKey, Value, Vm};
use libweb_rust::dom::node_class::NodeClassId;

use crate::bindings::cpp_cell::{LentCppCell, cpp_class};
use crate::bindings::dom_node::DomNode;
use crate::bindings::environment_settings_object::CppEnvironmentSettingsObject;

unsafe extern "C" {
    /// Clicks the element as if the user did, and returns whether it did.
    fn web_user_scripts_trusted_click(element: *mut c_void) -> bool;
}

/// Defines the function on the global object of the settings object, or takes it away again.
#[unsafe(no_mangle)]
pub extern "C" fn web_user_scripts_provide_trusted_click(
    settings_object: &LentCppCell<cpp_class::EnvironmentSettingsObject>,
    provide: bool,
) {
    let vm = settings_object.vm();
    let realm = CppEnvironmentSettingsObject::from_lent(settings_object).realm();
    let global = realm.global_object();
    let name = PropertyKey::from_utf8("ladybirdTrustedClick");
    if !provide {
        // NB: A script can only have made the property one that stays, which leaves nothing to do.
        let _ = global.internal_delete(vm, &name);
        return;
    }
    let function = NativeFunction::create(
        vm,
        (),
        |vm: &Vm, (): &()| {
            let argument = vm.argument(0);
            let element = argument
                .is_object()
                .then(|| argument.as_object())
                .and_then(|object| DomNode::of_wrapper(&object, NodeClassId::Element));
            // SAFETY: The wrapper, an argument of the running function, keeps the element alive.
            Ok(Value::from_bool(element.is_some_and(|element| unsafe {
                web_user_scripts_trusted_click(element.as_ptr())
            })))
        },
        1,
        &name,
        Some(realm),
        None,
        None,
    );
    global.define_direct_property(
        vm,
        &name,
        Value::from_object(function.upcast::<Object>()),
        PropertyAttributes::new(Attribute::CONFIGURABLE),
    );
}
