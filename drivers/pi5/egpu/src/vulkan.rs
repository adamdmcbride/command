use super::{vk, Card, Result};
use ash::{Entry, Instance};

pub fn check(card: &Card, explicit: bool, x11: bool) -> Result<()> {
    // SAFETY: borrowed function pointers, structures and handles stay within
    // their parents' lifetimes. No work is submitted to the temporary device.
    unsafe {
        let entry = Entry::load().map_err(|e| e.to_string())?;
        let app = vk::ApplicationInfo::default().api_version(vk::API_VERSION_1_2);
        let extensions = [
            ash::khr::surface::NAME.as_ptr(),
            ash::khr::xlib_surface::NAME.as_ptr(),
        ];
        let mut create = vk::InstanceCreateInfo::default().application_info(&app);
        if x11 {
            create = create.enabled_extension_names(&extensions);
        }
        let instance = entry
            .create_instance(&create, None)
            .map_err(|e| format!("Vulkan instance: {e:?}"))?;
        let surface = x11.then(|| ash::khr::xlib_surface::Instance::new(&entry, &instance));
        let result = probe(&instance, card, explicit, surface.as_ref());
        instance.destroy_instance(None);
        result
    }
}

fn probe(
    instance: &Instance,
    card: &Card,
    explicit: bool,
    surface: Option<&ash::khr::xlib_surface::Instance>,
) -> Result<()> {
    // SAFETY: every physical device and queue index comes from the live instance.
    unsafe {
        let devices = instance
            .enumerate_physical_devices()
            .map_err(|e| format!("{e:?}"))?;
        let [gpu] = devices.as_slice() else {
            return Err(format!(
                "expected one visible Vulkan adapter, found {}",
                devices.len()
            ));
        };
        let props = instance.get_physical_device_properties(*gpu);
        if props.device_type == vk::PhysicalDeviceType::CPU {
            return Err("CPU Vulkan implementation rejected".into());
        }
        let extensions = instance
            .enumerate_device_extension_properties(*gpu)
            .map_err(|e| format!("{e:?}"))?;
        if props.api_version < vk::API_VERSION_1_2
            || !extensions
                .iter()
                .any(|e| e.extension_name_as_c_str().ok() == Some(ash::ext::pci_bus_info::NAME))
        {
            return Err("need Vulkan 1.2 and VK_EXT_pci_bus_info".into());
        }
        let mut bus = vk::PhysicalDevicePCIBusInfoPropertiesEXT::default();
        let mut driver = vk::PhysicalDeviceDriverProperties::default();
        let mut info = vk::PhysicalDeviceProperties2::default()
            .push_next(&mut bus)
            .push_next(&mut driver);
        instance.get_physical_device_properties2(*gpu, &mut info);
        verify(
            card,
            explicit,
            props.vendor_id,
            props.device_id,
            driver.driver_id,
            [
                bus.pci_domain,
                bus.pci_bus,
                bus.pci_device,
                bus.pci_function,
            ],
        )?;
        let families = instance.get_physical_device_queue_family_properties(*gpu);
        let index = families
            .iter()
            .position(|q| q.queue_count > 0 && q.queue_flags.contains(vk::QueueFlags::GRAPHICS))
            .ok_or("no graphics queue")?;
        let queues = [vk::DeviceQueueCreateInfo::default()
            .queue_family_index(index as u32)
            .queue_priorities(&[1.0])];
        let swapchain = [ash::khr::swapchain::NAME.as_ptr()];
        let mut create = vk::DeviceCreateInfo::default().queue_create_infos(&queues);
        if let Some(xlib) = surface {
            can_present(xlib, *gpu, index as u32)?;
            create = create.enabled_extension_names(&swapchain);
        }
        let device = instance
            .create_device(*gpu, &create, None)
            .map_err(|e| format!("graphics device: {e:?}"))?;
        device.destroy_device(None);
    }
    Ok(())
}

fn can_present(
    xlib: &ash::khr::xlib_surface::Instance,
    gpu: vk::PhysicalDevice,
    index: u32,
) -> Result<()> {
    use std::ffi::{c_char, c_int, c_ulong, c_void};
    // Keep Xlib optional for headless checks. The child owns the connection
    // and never creates a window or changes the desktop.
    unsafe {
        let lib = libloading::Library::new("libX11.so.6").map_err(|e| e.to_string())?;
        let open = lib
            .get::<unsafe extern "C" fn(*const c_char) -> *mut vk::Display>(b"XOpenDisplay")
            .map_err(|e| e.to_string())?;
        let close = lib
            .get::<unsafe extern "C" fn(*mut vk::Display) -> c_int>(b"XCloseDisplay")
            .map_err(|e| e.to_string())?;
        let screen = lib
            .get::<unsafe extern "C" fn(*mut vk::Display) -> c_int>(b"XDefaultScreen")
            .map_err(|e| e.to_string())?;
        let visual = lib
            .get::<unsafe extern "C" fn(*mut vk::Display, c_int) -> *mut c_void>(b"XDefaultVisual")
            .map_err(|e| e.to_string())?;
        let id = lib
            .get::<unsafe extern "C" fn(*mut c_void) -> c_ulong>(b"XVisualIDFromVisual")
            .map_err(|e| e.to_string())?;
        let display = open(std::ptr::null());
        if display.is_null() {
            return Err("cannot open the game's X display".into());
        }
        let vis = visual(display, screen(display));
        let ok = !vis.is_null()
            && xlib.get_physical_device_xlib_presentation_support(
                gpu,
                index,
                display,
                id(vis) as u32,
            );
        close(display);
        if !ok {
            return Err("GPU cannot present to the game's X display".into());
        }
        Ok(())
    }
}
pub(super) fn verify(
    card: &Card,
    explicit: bool,
    vendor: u32,
    device: u32,
    driver: vk::DriverId,
    pci: [u32; 4],
) -> Result<()> {
    let driver_ok = if explicit {
        driver.as_raw() > 0
            && driver != vk::DriverId::MESA_LLVMPIPE
            && driver != vk::DriverId::MESA_V3DV
    } else {
        driver == card.provider()?.1
    };
    if !driver_ok || (vendor, device, pci) != (card.vendor, card.device, card.pci) {
        return Err("Vulkan driver or PCI identity mismatch".into());
    }
    Ok(())
}
