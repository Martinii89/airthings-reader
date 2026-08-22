#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use std::{
    env,
    error::Error,
    path::{Path, PathBuf},
    sync::{Arc, RwLock},
    thread,
    time::Duration,
};

#[cfg(target_os = "linux")]
use std::sync::mpsc;

use chrono::{DateTime, Local};
use clap::Parser;
use serde::Deserialize;
#[cfg(not(target_os = "linux"))]
use tray_icon::{
    menu::{Menu, MenuEvent, MenuItem, PredefinedMenuItem},
    Icon, TrayIcon, TrayIconAttributes,
};
#[cfg(not(target_os = "linux"))]
use winit::{
    application::ApplicationHandler,
    event::WindowEvent,
    event_loop::{ActiveEventLoop, EventLoop, EventLoopProxy},
    window::WindowId,
};

const POLL_INTERVAL: Duration = Duration::from_secs(30);
const AUTOSTART_NAME: &str = "Airthings Wave Plus Tray";

#[derive(Debug, Clone, Parser)]
#[command(
    name = "waveplus-tray",
    about = "Show the latest Airthings Wave Plus reading"
)]
struct Args {
    /// Set the dashboard URL without opening the configuration prompt.
    #[arg(long)]
    api_url: Option<String>,
}

#[derive(Debug, Clone)]
struct Config {
    api_url: Arc<RwLock<Option<String>>>,
    path: PathBuf,
}

#[derive(Debug, Clone, Deserialize)]
struct Reading {
    timestamp: String,
    humidity_pct: Option<f64>,
    radon_short_term_avg_bq_m3: Option<i64>,
    radon_long_term_avg_bq_m3: Option<i64>,
    temperature_c: Option<f64>,
    pressure_hpa: Option<f64>,
    co2_ppm: Option<f64>,
    voc_ppb: Option<f64>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Status {
    Green,
    Amber,
    Red,
    Gray,
}

impl Status {
    fn color(self) -> [u8; 4] {
        match self {
            Self::Green => [46, 125, 50, 255],
            Self::Amber => [255, 235, 59, 255],
            Self::Red => [198, 40, 40, 255],
            Self::Gray => [158, 158, 158, 255],
        }
    }

    fn rank(self) -> i8 {
        match self {
            Self::Green => 0,
            Self::Amber => 1,
            Self::Red => 2,
            Self::Gray => -1,
        }
    }

    #[cfg(not(target_os = "linux"))]
    fn label(self) -> &'static str {
        match self {
            Self::Green => "green",
            Self::Amber => "amber",
            Self::Red => "red",
            Self::Gray => "gray",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Band {
    Good,
    Warning,
    Poor,
    Low,
    High,
}

fn classify(value: Option<f64>, bands: &[(Option<f64>, Band)]) -> Option<Band> {
    let value = value?;
    bands
        .iter()
        .find(|(upper, _)| upper.map_or(true, |upper| value <= upper))
        .map(|(_, band)| *band)
}

fn status_for_band(band: Option<Band>) -> Status {
    match band {
        Some(Band::Good) => Status::Green,
        Some(Band::Warning | Band::Low | Band::High) => Status::Amber,
        Some(Band::Poor) => Status::Red,
        None => Status::Gray,
    }
}

fn metric_bands(reading: &Reading) -> [Option<Band>; 6] {
    [
        classify(
            reading.radon_short_term_avg_bq_m3.map(|v| v as f64),
            &[
                (Some(100.0), Band::Good),
                (Some(200.0), Band::Warning),
                (None, Band::Poor),
            ],
        ),
        classify(
            reading.radon_long_term_avg_bq_m3.map(|v| v as f64),
            &[
                (Some(100.0), Band::Good),
                (Some(200.0), Band::Warning),
                (None, Band::Poor),
            ],
        ),
        classify(
            reading.temperature_c,
            &[
                (Some(18.0), Band::Low),
                (Some(30.0), Band::Good),
                (None, Band::High),
            ],
        ),
        classify(
            reading.humidity_pct,
            &[
                (Some(25.0), Band::Poor),
                (Some(30.0), Band::Warning),
                (Some(60.0), Band::Good),
                (Some(70.0), Band::Warning),
                (None, Band::Poor),
            ],
        ),
        classify(
            reading.co2_ppm,
            &[
                (Some(800.0), Band::Good),
                (Some(1000.0), Band::Warning),
                (None, Band::Poor),
            ],
        ),
        classify(
            reading.voc_ppb,
            &[
                (Some(250.0), Band::Good),
                (Some(2000.0), Band::Warning),
                (None, Band::Poor),
            ],
        ),
    ]
}

fn classify_reading(reading: &Reading) -> Status {
    metric_bands(reading)
        .iter()
        .map(|band| status_for_band(*band))
        .max_by_key(|status| status.rank())
        .unwrap_or(Status::Gray)
}

fn band_label(band: Option<Band>) -> Option<&'static str> {
    match band {
        Some(Band::Good) => Some("good"),
        Some(Band::Warning) => Some("fair"),
        Some(Band::Poor) => Some("poor"),
        Some(Band::Low) => Some("low"),
        Some(Band::High) => Some("high"),
        None => None,
    }
}

fn with_band_label(value: String, band: Option<Band>) -> String {
    band_label(band).map_or(value.clone(), |label| format!("{value} ({label})"))
}

#[cfg(not(target_os = "linux"))]
fn make_icon(status: Status) -> Result<Icon, tray_icon::BadIcon> {
    const SIZE: usize = 32;
    let color = status.color();
    let mut rgba = vec![0; SIZE * SIZE * 4];
    let center = (SIZE as f32 - 1.0) / 2.0;
    let radius = center - 3.0;

    for y in 0..SIZE {
        for x in 0..SIZE {
            let dx = x as f32 - center;
            let dy = y as f32 - center;
            if dx * dx + dy * dy <= radius * radius {
                let offset = (y * SIZE + x) * 4;
                rgba[offset..offset + 4].copy_from_slice(&color);
            }
        }
    }
    Icon::from_rgba(rgba, SIZE as u32, SIZE as u32)
}

fn format_number(value: Option<f64>, suffix: &str, digits: usize) -> String {
    match value {
        Some(value) if digits == 0 => format!("{} {suffix}", value as i64),
        Some(value) => format!("{value:.digits$} {suffix}"),
        None => "n/a".to_string(),
    }
}

fn format_integer(value: Option<i64>) -> String {
    value.map_or_else(|| "n/a".to_string(), |value| format!("{value} Bq/m3"))
}

fn format_time(timestamp: &str) -> String {
    DateTime::parse_from_rfc3339(timestamp)
        .map(|date| {
            date.with_timezone(&Local)
                .format("%Y-%m-%d %H:%M")
                .to_string()
        })
        .unwrap_or_else(|_| timestamp.to_string())
}

fn summary(reading: &Reading) -> String {
    format!(
        "CO2 {} - {} - {}",
        format_number(reading.co2_ppm, "ppm", 0),
        format_number(reading.temperature_c, "C", 1),
        format_number(reading.humidity_pct, "%", 1),
    )
}

fn config_path() -> Result<PathBuf, Box<dyn Error>> {
    #[cfg(target_os = "windows")]
    let directory = env::var_os("APPDATA")
        .map(PathBuf::from)
        .ok_or("APPDATA is not set")?;

    #[cfg(not(target_os = "windows"))]
    let directory = env::var_os("XDG_CONFIG_HOME")
        .map(PathBuf::from)
        .or_else(|| env::var_os("HOME").map(|home| PathBuf::from(home).join(".config")))
        .ok_or("XDG_CONFIG_HOME or HOME is not set")?;

    Ok(directory.join("waveplus").join("api-url"))
}

fn normalize_api_url(value: &str) -> Result<String, Box<dyn Error>> {
    let value = value.trim().trim_end_matches('/');
    if value.is_empty() {
        return Err("dashboard URL cannot be empty".into());
    }
    if !value.starts_with("https://") && !value.starts_with("http://") {
        return Err("dashboard URL must start with http:// or https://".into());
    }
    Ok(value.to_string())
}

fn config_from_args(args: &Args) -> Result<Config, Box<dyn Error>> {
    let path = config_path()?;
    let saved_url = std::fs::read_to_string(&path)
        .ok()
        .filter(|value| !value.trim().is_empty())
        .map(|value| normalize_api_url(&value))
        .transpose()?;
    let api_url = args
        .api_url
        .as_deref()
        .map(normalize_api_url)
        .transpose()?
        .or(saved_url);
    Ok(Config {
        api_url: Arc::new(RwLock::new(api_url)),
        path,
    })
}

impl Config {
    fn api_url(&self) -> Option<String> {
        self.api_url.read().ok().and_then(|url| url.clone())
    }

    fn set_api_url(&self, url: String) -> Result<(), Box<dyn Error>> {
        if let Some(parent) = self.path.parent() {
            std::fs::create_dir_all(parent)?;
        }
        std::fs::write(&self.path, format!("{url}\n"))?;
        *self.api_url.write().map_err(|_| "config lock poisoned")? = Some(url);
        Ok(())
    }
}

fn fetch_latest(config: &Config) -> Result<Option<Reading>, Box<dyn Error + Send + Sync>> {
    let Some(api_url) = config.api_url() else {
        return Ok(None);
    };
    let response = ureq::get(&format!("{api_url}/api/readings/latest"))
        .header("User-Agent", "waveplus-tray/0.2")
        .call();

    match response {
        Ok(mut response) => Ok(Some(response.body_mut().read_json()?)),
        Err(ureq::Error::StatusCode(404)) => Ok(None),
        Err(error) => Err(Box::new(error)),
    }
}

fn configure_api_url(config: &Config) -> Result<bool, Box<dyn Error>> {
    let current = config.api_url().unwrap_or_default();
    let Some(value) = tinyfiledialogs::input_box(
        "Airthings Wave Plus",
        "Paste the dashboard URL (for example, https://example.com):",
        &current,
    ) else {
        return Ok(false);
    };
    let url = match normalize_api_url(&value) {
        Ok(url) => url,
        Err(error) => {
            tinyfiledialogs::message_box_ok(
                "Invalid dashboard URL",
                &error.to_string(),
                tinyfiledialogs::MessageBoxIcon::Error,
            );
            return Ok(false);
        }
    };
    config.set_api_url(url)?;
    Ok(true)
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum AutostartAction {
    Enable,
    Disable,
}

#[cfg(target_os = "linux")]
fn autostart_path() -> Result<PathBuf, Box<dyn Error>> {
    let home = env::var_os("HOME").ok_or("HOME is not set")?;
    Ok(PathBuf::from(home)
        .join(".config")
        .join("autostart")
        .join("waveplus-tray.desktop"))
}

#[cfg(target_os = "windows")]
fn windows_run_key() -> winreg::RegKey {
    use winreg::enums::HKEY_CURRENT_USER;

    winreg::RegKey::predef(HKEY_CURRENT_USER)
}

#[cfg(target_os = "windows")]
fn windows_autostart_command() -> Result<Option<String>, Box<dyn Error>> {
    let key = windows_run_key().open_subkey(r"Software\Microsoft\Windows\CurrentVersion\Run");
    match key {
        Ok(key) => match key.get_value(AUTOSTART_NAME) {
            Ok(value) => Ok(Some(value)),
            Err(error) if error.kind() == std::io::ErrorKind::NotFound => Ok(None),
            Err(error) => Err(error.into()),
        },
        Err(error) if error.kind() == std::io::ErrorKind::NotFound => Ok(None),
        Err(error) => Err(error.into()),
    }
}

#[cfg(target_os = "windows")]
fn registered_binary(command: &str) -> Option<PathBuf> {
    let command = command.trim();
    let path = command
        .strip_prefix('"')
        .and_then(|value| value.strip_suffix('"'))
        .unwrap_or(command);
    if path.is_empty() {
        None
    } else {
        Some(PathBuf::from(path))
    }
}

#[cfg(target_os = "linux")]
fn autostart_enabled() -> Result<bool, Box<dyn Error>> {
    Ok(autostart_path()?.is_file())
}

#[cfg(target_os = "windows")]
fn autostart_enabled() -> Result<bool, Box<dyn Error>> {
    let Some(command) = windows_autostart_command()? else {
        return Ok(false);
    };
    let Some(registered) = registered_binary(&command) else {
        return Ok(false);
    };
    Ok(registered == env::current_exe()?.canonicalize()?)
}

#[cfg(target_os = "linux")]
fn set_autostart(action: AutostartAction) -> Result<(), Box<dyn Error>> {
    let path = autostart_path()?;
    match action {
        AutostartAction::Disable => {
            if path.exists() {
                std::fs::remove_file(path)?;
            }
        }
        AutostartAction::Enable => {
            let binary = env::current_exe()?.canonicalize()?;
            if let Some(parent) = path.parent() {
                std::fs::create_dir_all(parent)?;
            }
            let escape = |value: &Path| {
                value
                    .to_string_lossy()
                    .replace('\\', "\\\\")
                    .replace('"', "\\\"")
            };
            let contents = format!(
                "[Desktop Entry]\nType=Application\nName={AUTOSTART_NAME}\nComment=Show Airthings Wave Plus sensor readings in the system tray\nExec=\"{}\"\nIcon=waveplus-tray\nTerminal=false\nX-GNOME-Autostart-enabled=true\nCategories=Utility;\n",
                escape(&binary),
            );
            std::fs::write(path, contents)?;
        }
    }
    Ok(())
}

#[cfg(target_os = "windows")]
fn set_autostart(action: AutostartAction) -> Result<(), Box<dyn Error>> {
    use winreg::enums::KEY_WRITE;

    match action {
        AutostartAction::Disable => {
            let key = windows_run_key().open_subkey_with_flags(
                r"Software\Microsoft\Windows\CurrentVersion\Run",
                KEY_WRITE,
            );
            match key {
                Ok(key) => match key.delete_value(AUTOSTART_NAME) {
                    Ok(()) => {}
                    Err(error) if error.kind() == std::io::ErrorKind::NotFound => {}
                    Err(error) => return Err(error.into()),
                },
                Err(error) if error.kind() == std::io::ErrorKind::NotFound => {}
                Err(error) => return Err(error.into()),
            }
        }
        AutostartAction::Enable => {
            let binary = env::current_exe()?.canonicalize()?;
            let (key, _) = windows_run_key()
                .create_subkey(r"Software\Microsoft\Windows\CurrentVersion\Run")?;
            key.set_value(AUTOSTART_NAME, &format!(r#""{}""#, binary.display()))?;
        }
    }
    Ok(())
}

#[cfg(not(any(target_os = "linux", target_os = "windows")))]
fn autostart_enabled() -> Result<bool, Box<dyn Error>> {
    Err("autostart is not supported on this platform".into())
}

#[cfg(not(any(target_os = "linux", target_os = "windows")))]
fn set_autostart(_: AutostartAction) -> Result<(), Box<dyn Error>> {
    Err("autostart is not supported on this platform".into())
}

#[cfg(not(target_os = "linux"))]
enum UserEvent {
    Reading(Result<Option<Reading>, String>),
    Menu(MenuEvent),
}

#[cfg(target_os = "linux")]
enum LinuxEvent {
    Reading(Result<Option<Reading>, String>),
    Command(LinuxCommand),
}

#[cfg(target_os = "linux")]
#[derive(Clone, Copy)]
enum LinuxCommand {
    ConfigureUrl,
    Refresh,
    ToggleAutostart,
    Quit,
}

#[cfg(not(target_os = "linux"))]
struct Ui {
    tray: TrayIcon,
    header: MenuItem,
    metrics: Vec<MenuItem>,
    configure: MenuItem,
    refresh: MenuItem,
    autostart: MenuItem,
    quit: MenuItem,
    last_status: Status,
}

#[cfg(not(target_os = "linux"))]
struct App {
    ui: Option<Ui>,
    config: Arc<Config>,
    proxy: EventLoopProxy<UserEvent>,
}

#[cfg(not(target_os = "linux"))]
impl Ui {
    fn new() -> Result<Self, Box<dyn Error>> {
        let menu = Menu::new();
        let header = MenuItem::new("Configure API URL", false, None);
        menu.append(&header)?;
        menu.append(&PredefinedMenuItem::separator())?;

        let labels = [
            "Temperature",
            "Humidity",
            "CO2",
            "VOC",
            "Radon (1h)",
            "Radon (long)",
            "Pressure",
            "Updated",
        ];
        let metrics = labels
            .into_iter()
            .map(|label| MenuItem::new(format!("{label}: -"), false, None))
            .collect::<Vec<_>>();
        for item in &metrics {
            menu.append(item)?;
        }
        menu.append(&PredefinedMenuItem::separator())?;
        let configure = MenuItem::new("Configure API URL...", true, None);
        let refresh = MenuItem::new("Refresh now", true, None);
        let autostart = MenuItem::new(autostart_label(), true, None);
        let quit = MenuItem::new("Quit", true, None);
        menu.append(&configure)?;
        menu.append(&refresh)?;
        menu.append(&autostart)?;
        menu.append(&quit)?;

        let icon = make_icon(Status::Gray)?;
        let tray = TrayIcon::new(TrayIconAttributes {
            tooltip: Some("Airthings Wave Plus - waiting for first reading".to_string()),
            title: Some("Wave Plus".to_string()),
            menu: Some(Box::new(menu)),
            icon: Some(icon),
            ..Default::default()
        })?;

        Ok(Self {
            tray,
            header,
            metrics,
            configure,
            refresh,
            autostart,
            quit,
            last_status: Status::Gray,
        })
    }

    fn apply_reading(&mut self, reading: &Reading) {
        let status = classify_reading(reading);
        if let Ok(icon) = make_icon(status) {
            let _ = self.tray.set_icon(Some(icon));
        }
        let bands = metric_bands(reading);
        let values = [
            with_band_label(format_number(reading.temperature_c, "C", 1), bands[2]),
            with_band_label(format_number(reading.humidity_pct, "%", 1), bands[3]),
            with_band_label(format_number(reading.co2_ppm, "ppm", 0), bands[4]),
            with_band_label(format_number(reading.voc_ppb, "ppb", 0), bands[5]),
            with_band_label(format_integer(reading.radon_short_term_avg_bq_m3), bands[0]),
            with_band_label(format_integer(reading.radon_long_term_avg_bq_m3), bands[1]),
            format_number(reading.pressure_hpa, "hPa", 1),
            format_time(&reading.timestamp),
        ];
        for (item, value) in self.metrics.iter().zip(values) {
            let label = item
                .text()
                .split_once(':')
                .map_or_else(|| item.text(), |(label, _)| label.to_string());
            item.set_text(format!("{label}: {value}"));
        }
        let summary = summary(reading);
        self.header.set_text(&summary);
        let _ = self.tray.set_tooltip(Some(format!(
            "Airthings Wave Plus\n{summary}\nupdated {}",
            format_time(&reading.timestamp)
        )));
        self.tray.set_title(Some(summary));
        if self.last_status.rank() < status.rank() && status != Status::Green {
            eprintln!("Airthings Wave Plus status changed to {}", status.label());
        }
        self.last_status = status;
    }

    fn show_error(&mut self, error: &str) {
        self.header.set_text("API unavailable");
        self.tray.set_title(Some("Wave Plus - API unavailable"));
        eprintln!("API poll failed: {error}");
    }
}

#[cfg(not(target_os = "linux"))]
fn autostart_label() -> String {
    match autostart_enabled() {
        Ok(true) => "Disable start on login".to_string(),
        Ok(false) => "Enable start on login".to_string(),
        Err(_) => "Start on login unavailable".to_string(),
    }
}

#[cfg(not(target_os = "linux"))]
impl ApplicationHandler<UserEvent> for App {
    fn resumed(&mut self, event_loop: &ActiveEventLoop) {
        if self.ui.is_some() {
            return;
        }
        match Ui::new() {
            Ok(created) => self.ui = Some(created),
            Err(error) => {
                eprintln!("failed to create tray icon: {error}");
                event_loop.exit();
            }
        }
    }

    fn user_event(&mut self, event_loop: &ActiveEventLoop, event: UserEvent) {
        match event {
            UserEvent::Reading(result) => {
                if let Some(ui) = self.ui.as_mut() {
                    match result {
                        Ok(Some(reading)) => ui.apply_reading(&reading),
                        Ok(None) => ui.show_error("no readings yet"),
                        Err(error) => ui.show_error(&error),
                    }
                }
            }
            UserEvent::Menu(event) => {
                if let Some(ui) = self.ui.as_mut() {
                    if event.id == *ui.quit.id() {
                        event_loop.exit();
                    } else if event.id == *ui.configure.id() {
                        match configure_api_url(&self.config) {
                            Ok(true) => {
                                ui.header.set_text("Refreshing...");
                                let refresh_config = self.config.clone();
                                let refresh_proxy = self.proxy.clone();
                                thread::spawn(move || {
                                    let result = fetch_latest(&refresh_config)
                                        .map_err(|error| error.to_string());
                                    let _ = refresh_proxy.send_event(UserEvent::Reading(result));
                                });
                            }
                            Ok(false) => {}
                            Err(error) => eprintln!("failed to save dashboard URL: {error}"),
                        }
                    } else if event.id == *ui.refresh.id() {
                        ui.header.set_text("Refreshing...");
                        let refresh_config = self.config.clone();
                        let refresh_proxy = self.proxy.clone();
                        thread::spawn(move || {
                            let result =
                                fetch_latest(&refresh_config).map_err(|error| error.to_string());
                            let _ = refresh_proxy.send_event(UserEvent::Reading(result));
                        });
                    } else if event.id == *ui.autostart.id() {
                        let action = match autostart_enabled() {
                            Ok(true) => AutostartAction::Disable,
                            Ok(false) => AutostartAction::Enable,
                            Err(error) => {
                                eprintln!("autostart unavailable: {error}");
                                return;
                            }
                        };
                        match set_autostart(action) {
                            Ok(()) => ui.autostart.set_text(autostart_label()),
                            Err(error) => eprintln!("failed to update autostart: {error}"),
                        }
                    }
                }
            }
        }
    }

    fn window_event(
        &mut self,
        _event_loop: &ActiveEventLoop,
        _window_id: WindowId,
        _event: WindowEvent,
    ) {
    }
}

#[cfg(not(target_os = "linux"))]
fn run_desktop(config: Arc<Config>) -> Result<(), Box<dyn Error>> {
    let event_loop = EventLoop::<UserEvent>::with_user_event().build()?;
    let proxy = event_loop.create_proxy();
    let menu_proxy = proxy.clone();
    MenuEvent::set_event_handler(Some(move |event| {
        let _ = menu_proxy.send_event(UserEvent::Menu(event));
    }));

    let poll_config = config.clone();
    let poll_proxy = proxy.clone();
    thread::spawn(move || loop {
        if poll_config.api_url().is_some() {
            let result = fetch_latest(&poll_config).map_err(|error| error.to_string());
            let _ = poll_proxy.send_event(UserEvent::Reading(result));
        }
        thread::sleep(POLL_INTERVAL);
    });

    let mut app = App {
        ui: None,
        config,
        proxy,
    };
    event_loop.run_app(&mut app)?;
    Ok(())
}

#[cfg(target_os = "linux")]
fn make_ksni_icon(status: Status) -> ksni::Icon {
    const SIZE: usize = 32;
    let [red, green, blue, alpha] = status.color();
    let mut data = Vec::with_capacity(SIZE * SIZE * 4);
    let center = (SIZE as f32 - 1.0) / 2.0;
    let radius = center - 3.0;

    for y in 0..SIZE {
        for x in 0..SIZE {
            let dx = x as f32 - center;
            let dy = y as f32 - center;
            if dx * dx + dy * dy <= radius * radius {
                data.extend_from_slice(&[alpha, red, green, blue]);
            } else {
                data.extend_from_slice(&[0, 0, 0, 0]);
            }
        }
    }
    ksni::Icon {
        width: SIZE as i32,
        height: SIZE as i32,
        data,
    }
}

#[cfg(target_os = "linux")]
struct LinuxTray {
    reading: Option<Reading>,
    status: Status,
    error: Option<String>,
    sender: mpsc::Sender<LinuxEvent>,
}

#[cfg(target_os = "linux")]
impl ksni::Tray for LinuxTray {
    const MENU_ON_ACTIVATE: bool = true;

    fn id(&self) -> String {
        "waveplus-tray".to_string()
    }

    fn title(&self) -> String {
        match (&self.reading, &self.error) {
            (_, Some(error)) => format!("Wave Plus - API unavailable: {error}"),
            (Some(reading), _) => summary(reading),
            (None, _) => "Airthings Wave Plus".to_string(),
        }
    }

    fn status(&self) -> ksni::Status {
        ksni::Status::Active
    }

    fn icon_pixmap(&self) -> Vec<ksni::Icon> {
        vec![make_ksni_icon(self.status)]
    }

    fn tool_tip(&self) -> ksni::ToolTip {
        ksni::ToolTip {
            title: "Airthings Wave Plus".to_string(),
            description: self.title(),
            ..Default::default()
        }
    }

    fn menu(&self) -> Vec<ksni::MenuItem<Self>> {
        use ksni::menu::StandardItem;

        let standard = |label: String, enabled: bool| {
            StandardItem {
                label,
                enabled,
                ..Default::default()
            }
            .into()
        };
        let command = |label: &str, command: LinuxCommand, sender: &mpsc::Sender<LinuxEvent>| {
            let sender = sender.clone();
            StandardItem {
                label: label.to_string(),
                activate: Box::new(move |_| {
                    let _ = sender.send(LinuxEvent::Command(command));
                }),
                ..Default::default()
            }
            .into()
        };

        let header = match (&self.reading, &self.error) {
            (_, Some(error)) => error.clone(),
            (Some(reading), _) => summary(reading),
            (None, _) => "Configure API URL".to_string(),
        };
        let mut items = vec![standard(header, false), ksni::MenuItem::Separator];

        if let Some(reading) = &self.reading {
            let bands = metric_bands(reading);
            let values = [
                with_band_label(format_number(reading.temperature_c, "C", 1), bands[2]),
                with_band_label(format_number(reading.humidity_pct, "%", 1), bands[3]),
                with_band_label(format_number(reading.co2_ppm, "ppm", 0), bands[4]),
                with_band_label(format_number(reading.voc_ppb, "ppb", 0), bands[5]),
                with_band_label(format_integer(reading.radon_short_term_avg_bq_m3), bands[0]),
                with_band_label(format_integer(reading.radon_long_term_avg_bq_m3), bands[1]),
                format_number(reading.pressure_hpa, "hPa", 1),
                format_time(&reading.timestamp),
            ];
            for (label, value) in [
                "Temperature",
                "Humidity",
                "CO2",
                "VOC",
                "Radon (1h)",
                "Radon (long)",
                "Pressure",
                "Updated",
            ]
            .into_iter()
            .zip(values)
            {
                items.push(standard(format!("{label}: {value}"), false));
            }
        }

        items.push(ksni::MenuItem::Separator);
        items.push(command(
            "Configure API URL...",
            LinuxCommand::ConfigureUrl,
            &self.sender,
        ));
        items.push(command("Refresh now", LinuxCommand::Refresh, &self.sender));
        let autostart_label = match autostart_enabled() {
            Ok(true) => "Disable start on login",
            Ok(false) => "Enable start on login",
            Err(_) => "Start on login unavailable",
        };
        items.push(command(
            autostart_label,
            LinuxCommand::ToggleAutostart,
            &self.sender,
        ));
        items.push(command("Quit", LinuxCommand::Quit, &self.sender));
        items
    }
}

#[cfg(target_os = "linux")]
fn run_linux(config: Arc<Config>) -> Result<(), Box<dyn Error>> {
    use ksni::blocking::TrayMethods;

    let (sender, receiver) = mpsc::channel();
    let tray = LinuxTray {
        reading: None,
        status: Status::Gray,
        error: None,
        sender: sender.clone(),
    };
    let handle = tray.spawn()?;
    let poll_config = config.clone();
    let poll_sender = sender.clone();
    thread::spawn(move || loop {
        if poll_config.api_url().is_some() {
            let result = fetch_latest(&poll_config).map_err(|error| error.to_string());
            let _ = poll_sender.send(LinuxEvent::Reading(result));
        }
        thread::sleep(POLL_INTERVAL);
    });

    loop {
        match receiver.recv()? {
            LinuxEvent::Reading(result) => {
                let _ = handle.update(|tray| match result {
                    Ok(Some(reading)) => {
                        tray.status = classify_reading(&reading);
                        tray.reading = Some(reading);
                        tray.error = None;
                    }
                    Ok(None) => tray.error = Some("no readings yet".to_string()),
                    Err(error) => {
                        eprintln!("API poll failed: {error}");
                        tray.error = Some(error);
                    }
                });
            }
            LinuxEvent::Command(LinuxCommand::ConfigureUrl) => {
                match configure_api_url(&config) {
                    Ok(true) => {
                        let refresh_config = config.clone();
                        let refresh_sender = sender.clone();
                        thread::spawn(move || {
                            let result =
                                fetch_latest(&refresh_config).map_err(|error| error.to_string());
                            let _ = refresh_sender.send(LinuxEvent::Reading(result));
                        });
                    }
                    Ok(false) => {}
                    Err(error) => eprintln!("failed to save dashboard URL: {error}"),
                }
                let _ = handle.update(|_| {});
            }
            LinuxEvent::Command(LinuxCommand::Refresh) => {
                let refresh_config = config.clone();
                let refresh_sender = sender.clone();
                thread::spawn(move || {
                    let result = fetch_latest(&refresh_config).map_err(|error| error.to_string());
                    let _ = refresh_sender.send(LinuxEvent::Reading(result));
                });
            }
            LinuxEvent::Command(LinuxCommand::ToggleAutostart) => {
                let action = match autostart_enabled() {
                    Ok(true) => AutostartAction::Disable,
                    Ok(false) => AutostartAction::Enable,
                    Err(error) => {
                        eprintln!("autostart unavailable: {error}");
                        continue;
                    }
                };
                if let Err(error) = set_autostart(action) {
                    eprintln!("failed to update autostart: {error}");
                }
                let _ = handle.update(|_| {});
            }
            LinuxEvent::Command(LinuxCommand::Quit) => {
                handle.shutdown();
                break;
            }
        }
    }
    Ok(())
}

fn main() {
    let result = (|| -> Result<(), Box<dyn Error>> {
        let args = Args::parse();
        let config = Arc::new(config_from_args(&args)?);
        #[cfg(target_os = "linux")]
        {
            run_linux(config)
        }
        #[cfg(not(target_os = "linux"))]
        {
            run_desktop(config)
        }
    })();

    if let Err(error) = result {
        eprintln!("waveplus-tray: {error}");
        std::process::exit(2);
    }
}
