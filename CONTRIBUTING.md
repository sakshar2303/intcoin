# Contributing to INTcoin

Thank you for your interest in contributing to INTcoin! This document provides guidelines for contributing to the project.

## Getting Started

1. Fork the repository on GitHub
2. Clone your fork locally
3. Set up the development environment following the README
4. Create a feature branch from `main`

## Development Workflow

### Building

```bash
cd depends && make -j$(nproc) && cd ..
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
cmake --build build -j$(nproc)
```

### Running Tests

```bash
./bin/test_intcoin                           # All tests
./bin/test_intcoin --run_test=wallet_tests   # Specific suite
ctest -L crypto                               # By label
```

## Code Style

- Use modern C++23 features where appropriate
- Follow existing naming conventions in the codebase
- Use `clang-format` with the project's `.clang-format` configuration
- Keep lines under 120 characters
- Use descriptive variable and function names

## Commit Guidelines

- Write clear, concise commit messages
- First line: summary (50 chars or less)
- Body: explain what and why, not how
- Reference issues with `Fixes #123` or `Relates to #123`

Example:
```
Fix transaction validation edge case

The previous implementation did not handle the case where...

Fixes #456
```

## Pull Request Process

1. Ensure all tests pass locally
2. Update documentation if needed
3. Keep PRs focused on a single change
4. Respond to review feedback promptly
5. Squash commits if requested

## Security

If you discover a security vulnerability, please report it privately to security@international-coin.org. Do not open a public issue.

## Code of Conduct

- Be respectful and inclusive
- Focus on constructive feedback
- Help others learn and grow

## Questions?

- Open a GitHub Discussion for general questions
- Join our [Discord](https://discord.gg/Y7dX4Ps2Ha) for real-time chat
- Check the [Wiki](https://github.com/INT-devs/intcoin/wiki) for documentation

## License

By contributing, you agree that your contributions will be licensed under the MIT License.
