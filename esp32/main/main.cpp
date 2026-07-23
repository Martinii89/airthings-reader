#include "application/application.hpp"

/* Inside .cpp file, app_main function must be declared with C linkage */
extern "C" void app_main(void) {
  Application app;
  app.run();
}
