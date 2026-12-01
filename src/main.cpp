#include "webscout/core/application.hpp"

int main(int argc, char **argv)
{
    webscout::core::Application application;
    return application.run(argc, argv);
}
