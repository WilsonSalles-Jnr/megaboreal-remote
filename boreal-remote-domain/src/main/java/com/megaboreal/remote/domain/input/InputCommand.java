package com.megaboreal.remote.domain.input;

public sealed interface InputCommand permits MouseCommand, KeyboardCommand {
}
