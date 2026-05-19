#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

volatile bool stableButtonState = HIGH;

volatile uint32_t gameTicks = 0;

// TFT object for display
Adafruit_ST7735 tft = Adafruit_ST7735(10, 8, 9);

// player variables
int pX = 64;
int pY = 110;
int oldPx = 64;
int oldPy = 110;
int score = 0;
bool isGameOver = false;

// bullet variables
bool bulletActive = false;
int bX = 0, bY = 0;
int oldBx = 0, oldBy = 0;

// enemy definition and variables
#define NUM_ENEMIES 8
struct Enemy
{
  int x, y;
  int oldX, oldY;
  int baseY;
  bool alive;
};
Enemy flock[NUM_ENEMIES];
int flockDir = 1;

// ememy projectiles definition and variables
#define NUM_SPARKS 5
struct Spark
{
  int x, y;
  int oldX, oldY;
  bool active;
  int speed;
};
Spark sparks[NUM_SPARKS];

uint16_t readADC(uint8_t channel)
{

  // clear old channel (lower 4 bits)
  ADMUX &= 0xF0;

  // select new channel
  ADMUX |= (channel & 0x0F);

  // start conversion
  ADCSRA |= (1 << ADSC);

  // wait until conversion is complete
  while (ADCSRA & (1 << ADSC))
    ;

  return ADC;
}

ISR(TIMER2_COMPA_vect)
{

  gameTicks++; // increment every 1ms

  static uint8_t count = 0;
  static bool lastRaw = HIGH;

  // read raw pin state (D3)
  bool currentRaw = (PIND & (1 << PD3));

  // check if stable
  if (currentRaw == lastRaw)
  {
    count++;
  }
  else
  {
    count = 0;
  }

  // update state after 20ms
  if (count >= 20)
  {
    stableButtonState = currentRaw;
    count = 0;
  }

  lastRaw = currentRaw;
}

// 16x16 ship bitmap (1 = pixel ON, 0 = transparent)
const unsigned char PROGMEM shipBitmap[] = {
    0b00000001, 0b10000000, // .......##.......
    0b00000001, 0b10000000, // .......##.......
    0b00000011, 0b11000000, // ......####......
    0b00000011, 0b11000000, // ......####......
    0b00000111, 0b11100000, // .....######.....
    0b00011101, 0b10111000, // ...###.##.###...
    0b00111111, 0b11111100, // ..############..
    0b00111111, 0b11111100, // ..############..
    0b01111111, 0b11111110, // .##############.
    0b11111111, 0b11111111, // ################
    0b11011011, 0b11011011, // ##.##.####.##.##
    0b11000011, 0b11000011, // ##....####....##
    0b10000001, 0b10000001, // #......##......#
    0b00000000, 0b00000000, // ................
    0b00000000, 0b00000000, // ................
    0b00000000, 0b00000000  // ................
};

void drawShip(int x, int y, uint16_t color)
{

  // draw bitmap
  tft.drawBitmap(x - 8, y - 8, shipBitmap, 16, 16, color);

  // draw engine flames

  // prevent trails left by flame by deleting the old flame sprite
  // and redrawing it at the new ship position
  if (color != ST77XX_BLACK)
  {
    tft.fillRect(x - 1, y + 6, 2, 3, ST77XX_ORANGE);
  }
  else
  {
    tft.fillRect(x - 1, y + 6, 2, 3, ST77XX_BLACK); // erase sprite
  }
}

void spawnSpark(int x, int y)
{

  for (int i = 0; i < NUM_SPARKS; i++)
  {

    if (!sparks[i].active)
    {
      sparks[i].x = x;
      // spawn right below enemy
      sparks[i].y = y + 4;

      sparks[i].oldX = x;
      sparks[i].oldY = y + 4;

      // random falling speed
      sparks[i].speed = random(2, 6);

      sparks[i].active = true;

      break;
    }
  }
}

void updateSparks()
{

  for (int i = 0; i < NUM_SPARKS; i++)
  {

    if (sparks[i].active)
    {
      // delete old sprite
      tft.fillRect(sparks[i].oldX - 1, sparks[i].oldY - 1, 3, 3, ST77XX_BLACK);

      // fall down
      sparks[i].y += sparks[i].speed;

      // player - spark collision
      if (abs(sparks[i].x - pX) < 7 && abs(sparks[i].y - pY) < 7)
      {
        isGameOver = true;
      }
      else if (sparks[i].y > 128)
      { // out of bounds
        sparks[i].active = false;
      }
      else
      {
        tft.fillRect(sparks[i].x - 1, sparks[i].y - 1, 3, 3, ST77XX_CYAN);
        sparks[i].oldX = sparks[i].x;
        sparks[i].oldY = sparks[i].y;
      }
    }
  }
}

// 8x8 MCU bitmap
const unsigned char PROGMEM mcuBitmap[] = {
    0b10100101, // #.#..#.#
    0b01111110, // .######.
    0b11000011, // ##....##
    0b01000010, // .#....#.
    0b01000010, // .#....#.
    0b11000011, // ##....##
    0b01111110, // .######.
    0b10100101  // #.#..#.#
};

void drawEnemy(int x, int y, uint16_t color)
{

  // draw bitmap
  tft.drawBitmap(x - 4, y - 4, mcuBitmap, 8, 8, color);

  if (color != ST77XX_BLACK)
  {

    tft.fillRect(x - 1, y - 1, 2, 2, ST77XX_YELLOW);
  }
  else
  {
    // erase middle part
    tft.fillRect(x - 1, y - 1, 2, 2, ST77XX_BLACK);
  }
}

void updateEnemies()
{
  bool hitEdge = false;

  for (int i = 0; i < NUM_ENEMIES; i++)
  {
    if (flock[i].alive)
    {

      // save coords
      flock[i].oldX = flock[i].x;
      flock[i].oldY = flock[i].y;

      // erase old sprite
      drawEnemy(flock[i].oldX, flock[i].oldY, ST77XX_BLACK);

      // new X
      flock[i].x += flockDir * 2;

      // check collision with screen edge
      if (flock[i].x < 10 || flock[i].x > 118)
      {
        hitEdge = true;
      }
      if (flock[i].y < 10)
      {
        flock[i].y = 10;
      }

      // new Y
      // 0.15 frequency and 8 amplitude
      flock[i].y = flock[i].baseY + (int)(sin(flock[i].x * 0.15) * 8);

      // draw new sprite
      drawEnemy(flock[i].x, flock[i].y, ST77XX_RED);

      // ~2% at any frame that the enemy will shoot
      if (random(0, 100) < 2)
      {
        spawnSpark(flock[i].x, flock[i].y);
      }

      // player - enemy collision
      if (abs(flock[i].x - pX) < 8 && abs(flock[i].y - pY) < 8)
      {
        isGameOver = true;
      }
    }
  }

  // change direction
  if (hitEdge)
  {
    flockDir *= -1;
  }
}

void respawnEnemies()
{
  int startX = 24;
  int currentY = 20;

  for (int i = 0; i < NUM_ENEMIES; i++)
  {
    flock[i].x = startX;
    flock[i].baseY = currentY;
    flock[i].y = flock[i].baseY;
    flock[i].oldX = flock[i].x;
    flock[i].oldY = flock[i].y;
    flock[i].alive = true;

    startX += 26;

    // 4 enemies on each row
    if (i == 3)
    {
      startX = 24;
      currentY = 40;
    }
  }
}

void updatePlayerBullet()
{
  if (bulletActive)
  {

    // delete old bullet
    tft.drawFastVLine(oldBx, oldBy, 4, ST77XX_BLACK);

    // move new bullet up
    // this gives the motion effect
    bY -= 6;

    // check if bullet is out of bounds
    if (bY < 0)
    {

      // ready to shoot a new bullet
      bulletActive = false;
    }
    else
    {

      // draw new bullet
      tft.drawFastVLine(bX, bY, 4, ST77XX_YELLOW);
      oldBy = bY;

      // bullet - enemy collision
      for (int i = 0; i < NUM_ENEMIES; i++)
      {
        if (flock[i].alive && abs(bX - flock[i].x) < 5 && abs(bY - flock[i].y) < 5)
        {

          flock[i].alive = false; // kill enemy
          bulletActive = false;   // destroy bullet

          // erase enemy and bullet from the screen
          tft.drawFastVLine(bX, bY, 4, ST77XX_BLACK);
          drawEnemy(flock[i].x, flock[i].y, ST77XX_BLACK);

          score += 10;

          // check if all enemies are dead
          bool allDead = true;
          for (int j = 0; j < NUM_ENEMIES; j++)
          {
            if (flock[j].alive)
            {
              allDead = false;
              break;
            }
          }

          // if all enemies are dead, generate next wave
          if (allDead)
          {
            respawnEnemies();
          }

          break;
        }
      }
    }
  }
}

void resetGame()
{
  pX = 64;
  pY = 110;
  oldPx = 64;
  oldPy = 110;
  score = 0;
  isGameOver = false;
  bulletActive = false;

  respawnEnemies();

  for (int i = 0; i < NUM_SPARKS; i++)
  {
    sparks[i].active = false;
  }

  tft.fillScreen(ST77XX_BLACK);
}

void showGameOver()
{
  tft.fillScreen(ST77XX_RED);
  tft.setTextColor(ST77XX_WHITE);
  tft.setTextSize(2);
  tft.setCursor(10, 40);
  tft.print("GAME OVER");

  tft.setTextSize(1);
  tft.setCursor(37, 70);
  tft.print("Score: ");
  tft.print(score);

  tft.setCursor(28, 100);
  tft.print("PRESS START!");

  // wait for button press
  while (stableButtonState == HIGH)
  {
    delay(5);
  }

  // wait for button release as well
  // to not shoot the moment the game starts
  while (stableButtonState == LOW)
  {
    delay(5);
  }

  resetGame();
}

void setup()
{

  // GPIO config

  // PB0 (D8 - RES), PB1 (D9 - DC), PB2 (D10 - CS)
  // PB3 (D11 - MOSI), PB5 (D13 - SCL)
  DDRB |= (1 << PB0) | (1 << PB1) | (1 << PB2) | (1 << PB3) | (1 << PB5);

  // "shoot" button on PD3
  DDRD &= ~(1 << PD3); // input
  PORTD |= (1 << PD3); // internal pull-up

  // ADC config

  // AVCC with external capacitor at AREF pin (channel 0, by default)
  ADMUX = (1 << REFS0);

  // activate ADC + prescaler 128 (16MHz / 128 = 125kHz)
  ADCSRA = (1 << ADEN) | (1 << ADPS2) | (1 << ADPS1) | (1 << ADPS0);

  // timer2 config (1ms)

  cli();
  TCCR2A = (1 << WGM21);   // CTC
  TCCR2B = (1 << CS22);    // prescaler 64
  OCR2A = 249;             // value for 1ms
  TIMSK2 |= (1 << OCIE2A); // compare with OCR2A
  sei();                   // activate global interrupts

  // display config

  tft.initR(INITR_144GREENTAB);

  // initial splash screen

  tft.fillScreen(ST77XX_BLACK);
  tft.setTextColor(ST77XX_WHITE);
  tft.setTextSize(1);
  tft.setCursor(10, 50);
  tft.print("MICRO INVADERS");
  tft.setCursor(28, 100);
  tft.setTextColor(ST77XX_YELLOW);
  tft.print("PRESS START!");

  // wait for button press to start game
  while (stableButtonState == HIGH)
  {
    delay(5);
  }

  // wait for button release as well
  // to not shoot the moment the game starts
  while (stableButtonState == LOW)
  {
    delay(5);
  }

  // start game

  resetGame();
}

void loop()
{

  static uint32_t lastTick = 0;

  // run game loop every 30ms (~33 FPS)
  if (gameTicks - lastTick >= 30)
  {

    if (isGameOver)
    {
      showGameOver();
    }

    lastTick = gameTicks;

    int rawX = analogRead(0); // A[0]
    int rawY = analogRead(1); // A[1]

    // define screen borders

    // X
    if (rawX < 400 && pX > 8)
    {
      pX -= 3;
    }
    if (rawX > 600 && pX < 120)
    {
      pX += 3;
    }

    // Y
    if (rawY < 400 && pY > 10)
    {
      pY -= 3;
    }
    if (rawY > 600 && pY < 118)
    {
      pY += 3;
    }

    // check if player shoots
    if (stableButtonState == LOW && !bulletActive)
    {
      bulletActive = true;
      bX = pX;
      bY = pY - 8;
      oldBx = bX;
      oldBy = bY;
    }

    updateEnemies();
    updatePlayerBullet();
    updateSparks();

    // draw ship

    // for movement, erase old sprite
    // and redraw it at new position
    if (oldPx != pX || oldPy != pY)
    {
      drawShip(oldPx, oldPy, ST77XX_BLACK); // erase old ship
      drawShip(pX, pY, ST77XX_GREEN);       // redraw at new position

      oldPx = pX;
      oldPy = pY;
    }
    else
    {
      drawShip(pX, pY, ST77XX_GREEN);
    }

    // show score

    tft.setCursor(37, 0);
    tft.setTextColor(ST77XX_GREEN, ST77XX_BLACK);
    tft.print("Score: ");
    tft.print(score);
  }
}
