package com.megaboreal.remote.infrastructure.windows.process;

import com.megaboreal.remote.application.ports.ApplicationLauncherPort;
import com.megaboreal.remote.domain.application.AllowedApplication;
import com.megaboreal.remote.domain.application.ApplicationId;
import com.megaboreal.remote.domain.exception.DomainException;
import com.megaboreal.remote.infrastructure.config.BorealProperties;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.Map;
import java.util.UUID;
import java.util.stream.Collectors;

/**
 * Launches applications exclusively from the host-side allowlist configured
 * in application.yml. Clients send only the application ID; executable paths
 * are never accepted from the wire and processes are started without a shell.
 */
public class ConfigApplicationLauncher implements ApplicationLauncherPort {

    private static final Logger log = LoggerFactory.getLogger(ConfigApplicationLauncher.class);

    private final Map<UUID, BorealProperties.ApplicationEntry> catalog;

    public ConfigApplicationLauncher(BorealProperties properties) {
        this.catalog = properties.getApplications().stream()
                .filter(BorealProperties.ApplicationEntry::isEnabled)
                .collect(Collectors.toMap(
                        entry -> UUID.fromString(entry.getId()),
                        entry -> entry,
                        (a, b) -> a));
    }

    @Override
    public List<AllowedApplication> listAllowed() {
        return catalog.values().stream()
                .map(entry -> new AllowedApplication(
                        new ApplicationId(UUID.fromString(entry.getId())),
                        entry.getName(),
                        entry.isEnabled()))
                .toList();
    }

    @Override
    public void launch(ApplicationId applicationId) {
        BorealProperties.ApplicationEntry entry = catalog.get(applicationId.value());
        if (entry == null) {
            throw new DomainException("Application not allowed");
        }
        Path executable = Path.of(entry.getExecutable());
        if (!Files.isRegularFile(executable)) {
            throw new DomainException("Application executable not found");
        }
        try {
            new ProcessBuilder(executable.toString())
                    .redirectErrorStream(false)
                    .start();
            log.info("Launched application {}", entry.getName());
        } catch (IOException e) {
            throw new DomainException("Failed to launch application", e);
        }
    }
}
