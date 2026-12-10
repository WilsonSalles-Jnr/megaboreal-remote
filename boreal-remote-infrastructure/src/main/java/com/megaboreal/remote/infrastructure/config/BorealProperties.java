package com.megaboreal.remote.infrastructure.config;

import org.springframework.boot.context.properties.ConfigurationProperties;

import java.util.ArrayList;
import java.util.List;

@ConfigurationProperties(prefix = "boreal")
public class BorealProperties {

    private final Network network = new Network();
    private final Streaming streaming = new Streaming();
    private final Input input = new Input();
    private final Gamepad gamepad = new Gamepad();
    private final Session session = new Session();
    private final NativeEngine nativeEngine = new NativeEngine();
    private List<ApplicationEntry> applications = new ArrayList<>();

    public Network getNetwork() {
        return network;
    }

    public Streaming getStreaming() {
        return streaming;
    }

    public Input getInput() {
        return input;
    }

    public Gamepad getGamepad() {
        return gamepad;
    }

    public Session getSession() {
        return session;
    }

    public NativeEngine getNativeEngine() {
        return nativeEngine;
    }

    public List<ApplicationEntry> getApplications() {
        return applications;
    }

    public void setApplications(List<ApplicationEntry> applications) {
        this.applications = applications;
    }

    public static class Network {
        private boolean lanOnly = true;

        public boolean isLanOnly() {
            return lanOnly;
        }

        public void setLanOnly(boolean lanOnly) {
            this.lanOnly = lanOnly;
        }
    }

    public static class Streaming {
        private int width = 1920;
        private int height = 1080;
        private int fps = 30;
        private String videoCodec = "H264";
        private long videoBitrate = 6_000_000L;
        private boolean audioEnabled = true;
        private String audioCodec = "OPUS";
        private int audioChannels = 2;
        private int audioSampleRate = 48_000;

        public int getWidth() { return width; }
        public void setWidth(int width) { this.width = width; }
        public int getHeight() { return height; }
        public void setHeight(int height) { this.height = height; }
        public int getFps() { return fps; }
        public void setFps(int fps) { this.fps = fps; }
        public String getVideoCodec() { return videoCodec; }
        public void setVideoCodec(String videoCodec) { this.videoCodec = videoCodec; }
        public long getVideoBitrate() { return videoBitrate; }
        public void setVideoBitrate(long videoBitrate) { this.videoBitrate = videoBitrate; }
        public boolean isAudioEnabled() { return audioEnabled; }
        public void setAudioEnabled(boolean audioEnabled) { this.audioEnabled = audioEnabled; }
        public String getAudioCodec() { return audioCodec; }
        public void setAudioCodec(String audioCodec) { this.audioCodec = audioCodec; }
        public int getAudioChannels() { return audioChannels; }
        public void setAudioChannels(int audioChannels) { this.audioChannels = audioChannels; }
        public int getAudioSampleRate() { return audioSampleRate; }
        public void setAudioSampleRate(int audioSampleRate) { this.audioSampleRate = audioSampleRate; }
    }

    public static class Input {
        private boolean enabled = true;
        private double mouseSensitivity = 1.0;
        private double deadzone = 0.15;
        private int maxEventsPerSecond = 120;

        public boolean isEnabled() { return enabled; }
        public void setEnabled(boolean enabled) { this.enabled = enabled; }
        public double getMouseSensitivity() { return mouseSensitivity; }
        public void setMouseSensitivity(double mouseSensitivity) { this.mouseSensitivity = mouseSensitivity; }
        public double getDeadzone() { return deadzone; }
        public void setDeadzone(double deadzone) { this.deadzone = deadzone; }
        public int getMaxEventsPerSecond() { return maxEventsPerSecond; }
        public void setMaxEventsPerSecond(int maxEventsPerSecond) { this.maxEventsPerSecond = maxEventsPerSecond; }
    }

    public static class Gamepad {
        private String mode = "vigem-x360";
        private String library = "vigemclient";
        private int maxEventsPerSecond = 120;

        public String getMode() { return mode; }
        public void setMode(String mode) { this.mode = mode; }
        public String getLibrary() { return library; }
        public void setLibrary(String library) { this.library = library; }
        public int getMaxEventsPerSecond() { return maxEventsPerSecond; }
        public void setMaxEventsPerSecond(int maxEventsPerSecond) { this.maxEventsPerSecond = maxEventsPerSecond; }
    }

    public static class Session {
        private int maxControllerSessions = 1;
        private int idleTimeoutSeconds = 60;

        public int getMaxControllerSessions() { return maxControllerSessions; }
        public void setMaxControllerSessions(int maxControllerSessions) { this.maxControllerSessions = maxControllerSessions; }
        public int getIdleTimeoutSeconds() { return idleTimeoutSeconds; }
        public void setIdleTimeoutSeconds(int idleTimeoutSeconds) { this.idleTimeoutSeconds = idleTimeoutSeconds; }
    }

    public static class NativeEngine {
        private String executable = "./native/boreal-media-engine.exe";
        private String pipeName = "boreal-remote-media";
        private int startupTimeoutSeconds = 15;
        private List<String> args = new ArrayList<>();

        public String getExecutable() { return executable; }
        public void setExecutable(String executable) { this.executable = executable; }
        public String getPipeName() { return pipeName; }
        public void setPipeName(String pipeName) { this.pipeName = pipeName; }
        public int getStartupTimeoutSeconds() { return startupTimeoutSeconds; }
        public void setStartupTimeoutSeconds(int startupTimeoutSeconds) { this.startupTimeoutSeconds = startupTimeoutSeconds; }
        public List<String> getArgs() { return args; }
        public void setArgs(List<String> args) { this.args = args; }
    }

    public static class ApplicationEntry {
        private String id;
        private String name;
        private String executable;
        private boolean enabled = true;

        public String getId() { return id; }
        public void setId(String id) { this.id = id; }
        public String getName() { return name; }
        public void setName(String name) { this.name = name; }
        public String getExecutable() { return executable; }
        public void setExecutable(String executable) { this.executable = executable; }
        public boolean isEnabled() { return enabled; }
        public void setEnabled(boolean enabled) { this.enabled = enabled; }
    }
}
