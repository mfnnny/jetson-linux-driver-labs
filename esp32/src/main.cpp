#include <Arduino.h>

const int jetsonInput = 23;
const int ledPin = 2;

void setup()
{
    Serial.begin(115200);
    pinMode(jetsonInput, INPUT_PULLDOWN);
    pinMode(ledPin, OUTPUT);
    digitalWrite(ledPin, LOW);
}

void loop()
{
    int state = digitalRead(jetsonInput);
    digitalWrite(ledPin, state);

    Serial.print("GPIO23 = ");
    Serial.println(state);
    delay(500);
}
