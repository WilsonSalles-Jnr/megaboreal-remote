package com.megaboreal.remote.web.controller;

import com.megaboreal.remote.application.ports.ApplicationLauncherPort;
import com.megaboreal.remote.domain.application.ApplicationId;
import com.megaboreal.remote.domain.exception.DomainException;
import com.megaboreal.remote.web.dto.ApplicationDto;
import org.springframework.http.ResponseEntity;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RestController;

import java.util.List;
import java.util.UUID;

@RestController
@RequestMapping("/api/v1/applications")
public class ApplicationController {

    private final ApplicationLauncherPort launcher;

    public ApplicationController(ApplicationLauncherPort launcher) {
        this.launcher = launcher;
    }

    @GetMapping
    public List<ApplicationDto> list() {
        return launcher.listAllowed().stream().map(ApplicationDto::of).toList();
    }

    @PostMapping("/{id}/launch")
    public ResponseEntity<Void> launch(@PathVariable String id) {
        try {
            launcher.launch(new ApplicationId(UUID.fromString(id)));
            return ResponseEntity.accepted().build();
        } catch (IllegalArgumentException | DomainException e) {
            return ResponseEntity.badRequest().build();
        }
    }
}
