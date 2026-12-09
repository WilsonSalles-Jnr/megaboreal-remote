package com.megaboreal.remote.application.ports;

import com.megaboreal.remote.domain.application.AllowedApplication;
import com.megaboreal.remote.domain.application.ApplicationId;

import java.util.List;

public interface ApplicationLauncherPort {

    List<AllowedApplication> listAllowed();

    /**
     * Launches an application resolved from the host-side allowlist.
     * Implementations must never accept paths or arguments from the client.
     */
    void launch(ApplicationId applicationId);
}
